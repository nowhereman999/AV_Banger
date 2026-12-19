#!/usr/bin/env python3
"""MC6809 wire-timing and protocol test suite for avbdrv1.asm fast links
(AVB_LINK576=1 CoCo 2 57600 @ 0.895 MHz, AVB_LINK115=1 CoCo 3 115200 8N2 @ 1.79 MHz).

Run with the MC6809 Python environment:
  python3 coco/test_fast_links.py [--baseline PATH_TO_V130_AVBDRV1]
"""
import argparse
import re
import subprocess
import tempfile
from pathlib import Path
from MC6809.components.cpu6809 import CPU
from MC6809.components.memory import Memory
from MC6809.core.configs import BaseConfig

HERE = Path(__file__).resolve().parent
DRV = HERE / "avbdrv1.asm"
ORG = 0x3000
DATA = 0x5000
SPRPOS = bytes([0x40, 0x11, 0x00, 0x00, 0xA0, 0x00, 0x64])  # 7-byte sprite move
NTSC_089 = 894886.25
NTSC_179 = 1789772.5


def frame(cmd, data=b""):
    body = bytes([len(data), cmd]) + bytes(data)
    chk = (-sum(body)) & 0xFF
    return bytes([0x7E]) + body + bytes([chk])


def assemble(src, defs="", expect_fail=False):
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        asm = td / "t.asm"
        binf = td / "t.bin"
        lstf = td / "t.lst"
        symf = td / "t.sym"
        asm.write_text(" opt c\n opt cd\n%s\n org $%04X\n" % (defs, ORG) + src)
        p = subprocess.run(
            ["lwasm", "--6809", "-I", str(HERE), "-fraw",
             "--output=" + str(binf), "--list=" + str(lstf), "--symbol-dump=" + str(symf), str(asm)],
            capture_output=True, text=True
        )
        if expect_fail:
            assert p.returncode != 0, "Expected assembly failure for:\n" + defs
            return p.stderr
        assert p.returncode == 0, "lwasm failed:\n" + p.stdout + "\n" + p.stderr
        raw = binf.read_bytes()
        lst = lstf.read_text()
        syms = {}
        for line in symf.read_text().splitlines():
            m = re.match(r"^(\S+)\s+EQU\s+\$([0-9A-F]+)", line)
            if m:
                syms[m.group(1)] = int(m.group(2), 16)
        return raw, syms, lst


def parse_cycles(lst):
    ins = []
    cyc = {}
    for line in lst.splitlines():
        m = re.match(r"^([0-9A-F]{4}) [0-9A-F]+ .*?\[(\d+)(?:\+(\d+))?\]\s+(.*)", line)
        if m:
            addr = int(m.group(1), 16)
            cost = int(m.group(2)) + int(m.group(3) or 0)
            cyc[addr] = cost
            ins.append((addr, cost, m.group(4).split(";")[0].strip()))
    return ins, cyc


class Cfg(BaseConfig):
    RAM_START = 0x0000; RAM_END = 0x7FFF; ROM_START = 0x8000; ROM_END = 0xFFFF


class WireCoCo:
    """Cycle-accurate 6809 bit-banger simulator supporting dynamic baud switching."""
    def __init__(self, raw, syms, cyc, cpu_hz, baud=38400):
        self.syms = syms
        self.cyc = cyc
        self.cpu_hz = cpu_hz
        self.baud = baud
        self.ticks = 0
        self.tx_edges = []   # (cycle, bit)
        self.tx_bytes = []   # (baud, byte, start_cycle, stop_cycle)
        self._tx_state = "idle"
        self._tx_start = 0
        self._tx_bits = []
        self.rx_events = []  # sorted list of (cycle, bit)
        self._rx_idx = 0
        self._rx_level = 1
        self.on_tx_byte = None  # callback(sim, baud, byte, stop_cycle)

        cfg = Cfg({"verbosity": None, "trace": None})
        self.mem = Memory(cfg)
        self.mem.load(ORG, raw)
        self.mem.add_write_byte_callback(self._w_ff20, 0xFF20)
        self.mem.add_read_byte_callback(self._r_ff20, 0xFF20)
        self.mem.add_read_byte_callback(self._r_ff22, 0xFF22)
        self.cpu = CPU(self.mem, cfg)
        self.dac = 0x80

    @property
    def cpb(self):
        return self.cpu_hz / self.baud

    def set_baud(self, baud):
        self.baud = baud
        self._tx_state = "idle"

    def _r_ff20(self, cyc, op, addr):
        return (self.dac & 0xFC) | 0x02

    def _r_ff22(self, cyc, op, addr):
        while self._rx_idx < len(self.rx_events) and self.rx_events[self._rx_idx][0] <= self.ticks:
            self._rx_level = self.rx_events[self._rx_idx][1]
            self._rx_idx += 1
        return self._rx_level & 1

    def schedule_rx_bytes(self, data, start_cycle, baud=None, stop_bits=2):
        b = baud or self.baud
        cpb = self.cpu_hz / b
        t = float(start_cycle)
        ev = []
        for byte in data:
            ev.append((int(round(t)), 0))  # start bit
            for i in range(8):
                ev.append((int(round(t + (i + 1) * cpb)), (byte >> i) & 1))
            ev.append((int(round(t + 9 * cpb)), 1))  # stop bit(s)
            t += (9 + stop_bits) * cpb
        self.rx_events.extend(ev)
        self.rx_events.sort(key=lambda x: x[0])

    def _w_ff20(self, cyc, op, addr, val):
        bit = (val >> 1) & 1
        t = self.ticks
        self.tx_edges.append((t, bit))
        if self._tx_state == "idle":
            if bit == 0:
                self._tx_state = "active"
                self._tx_start = t
                self._tx_bits = []
        else:
            cpb = self.cpb
            dt = t - self._tx_start
            self._tx_bits.append((dt, bit))
            if dt >= 8.5 * cpb:
                byte = 0
                for k in range(8):
                    sample_t = (k + 1.5) * cpb
                    lvl = 0
                    for edt, ebit in self._tx_bits:
                        if edt <= sample_t:
                            lvl = ebit
                        else:
                            break
                    byte |= (lvl << k)
                assert bit == 1, "Missing stop bit at baud=%d dt=%.1f byte=$%02X" % (self.baud, dt, byte)
                self._tx_state = "idle"
                self.tx_bytes.append((self.baud, byte, self._tx_start, t))
                if self.on_tx_byte:
                    self.on_tx_byte(self, self.baud, byte, t)

    def call(self, name, a=0, b=0, x=0, y=0x1234, u=0x5678, dp=0, max_steps=2000000):
        halt = 0x0100
        self.mem.write_byte(0x0FFE, halt >> 8)
        self.mem.write_byte(0x0FFF, halt & 0xFF)
        self.cpu.system_stack_pointer.set(0x0FFE)
        self.cpu.accu_a.set(a & 0xFF)
        self.cpu.accu_b.set(b & 0xFF)
        self.cpu.index_x.set(x & 0xFFFF)
        self.cpu.index_y.set(y & 0xFFFF)
        self.cpu.user_stack_pointer.set(u & 0xFFFF)
        self.cpu.direct_page.set(dp & 0xFF)
        self.cpu.set_cc(0)
        self.cpu.program_counter.set(self.syms[name])
        t0 = self.ticks
        for _ in range(max_steps):
            pc = self.cpu.program_counter.value
            if pc == halt:
                return self.ticks - t0
            c = self.cyc.get(pc, 4)
            self.cpu.get_and_call_next_op()
            self.ticks += c
        raise RuntimeError("Timeout running %s at PC=$%04X" % (name, self.cpu.program_counter.value))


def test_guards():
    bad = [
        ("AVB_LINK576 equ 1\nAVB_LINK115 equ 1", "both enabled"),
        ("AVB_LINK576 equ 1\nFAST equ 1", "576 with FAST=1"),
        ("AVB_LINK576 equ 1\nAVB_COCO1_TIMING equ 1", "576 with COCO1"),
        ("AVB_LINK576 equ 1\nAVB_MINIMAL equ 1", "576 with MINIMAL"),
        ("AVB_LINK115 equ 1\nFAST equ 0", "115 with FAST=0"),
        ("AVB_LINK115 equ 1\nFAST equ 1\nAVB_COCO1_TIMING equ 1", "115 with COCO1"),
        ("AVB_LINK115 equ 1\nFAST equ 1\nAVB_MINIMAL equ 1", "115 with MINIMAL"),
    ]
    for defs, label in bad:
        err = assemble(' include "avbdrv1.asm"\n', defs=defs, expect_fail=True)
        assert "ERROR" in err.upper(), "Expected ERROR message for %s: %s" % (label, err)
    print("PASS assembly guards (%d invalid combinations rejected)" % len(bad))


def test_static_timing():
    _, syms576, lst576 = assemble(' include "avbdrv1.asm"\n', defs="AVB_LINK576 equ 1")
    ins, _ = parse_cycles(lst576)
    pos = {a: i for i, (a, c, s) in enumerate(ins)}
    def op(s):
        t = s.split()
        if t[0] in syms576:
            t = t[1:]
        return t[0].lower(), "".join(t[1:])

    edges = []
    ticks = 0
    for _, c, s in ins[pos[syms576["avb_txfast"]]:]:
        o, v = op(s)
        ticks += c
        if o == "stb" and v.upper() == ">$FF20":
            edges.append(ticks)
            if len(edges) == 10:
                break
    iv = [b - a for a, b in zip(edges, edges[1:])]
    assert iv == [16, 15, 16, 15, 16, 15, 16, 15, 16], "Bad avb_txfast intervals: %r" % (iv,)

    i = pos[syms576["avb_txrx576"]]
    tx_edges = 0
    ready = 0
    after_stop = False
    while True:
        a, c, s = ins[i]
        o, v = op(s)
        if after_stop:
            ready += c
            if a == syms576["avb_first576"]:
                break
        elif o == "stb" and v.upper() == ">$FF20":
            tx_edges += 1
            if tx_edges == 10:
                after_stop = True
        i += 1
    assert ready <= 12, "avb_txrx576 stop-to-first-poll too slow: %d" % ready

    t = 3
    samples = []
    for _, c, s in ins[pos[syms576["avb_got576"]]:]:
        o, v = op(s)
        t += c
        if o == "lda" and v == "<$22":
            samples.append(t)
            if len(samples) == 8:
                break
    bit = NTSC_089 / 57600
    for n, off in enumerate(samples, 1):
        assert n * bit < off and off + 14 < (n + 1) * bit, (n, off, bit)
    print("PASS static 57600 timing: TX=%r, stop->poll=%d cyc, RX samples=%r" % (iv, ready, samples))

    _, syms115, lst115 = assemble(' include "avbdrv1.asm"\n', defs="FAST equ 1\nAVB_LINK115 equ 1")
    ins, _ = parse_cycles(lst115)
    pos = {a: i for i, (a, c, s) in enumerate(ins)}
    def op115(s):
        t = s.split()
        if t[0] in syms115:
            t = t[1:]
        return t[0].lower(), "".join(t[1:])

    for label, gap in (("avb_got115", 12), ("avb_got115_r", 14)):
        t = 3
        samples = []
        for _, c, s in ins[pos[syms115[label]]:]:
            o, v = op115(s)
            t += c
            if o == "lda" and v == "<$22":
                samples.append(t)
                if len(samples) == 8:
                    break
        for bit in (NTSC_179 / 115200, 124 / 8):
            for n, off in enumerate(samples, 1):
                assert n * bit < off and off + gap <= (n + 1) * bit, (label, gap, n, off, bit)
    print("PASS static 115200 timing: TX=%r, normal(12) and rollover(14) RX bit cells verified" % (iv,))


def test_57600_end_to_end():
    src = """
        include "avbdrv1.asm"
do_inline
        ldb #4
        lbsr AVB_TXINLINE
        fcb $AA,$55,$12,$34
        ldd #$CAFE
        rts
"""
    raw, syms, lst = assemble(src, defs="AVB_LINK576 equ 1")
    _, cyc = parse_cycles(lst)

    sim = WireCoCo(raw, syms, cyc, NTSC_089, baud=38400)
    rx_buf = bytearray()
    state = {"phase": "req"}

    def pi_576(s, baud, b, stop_t):
        rx_buf.append(b)
        if state["phase"] == "req" and bytes(rx_buf) == frame(0x33, bytes([5, 2, 0xE1, 0x00, 0x53])):
            assert baud == 38400
            rx_buf.clear()
            state["phase"] = "cfm"
            s.schedule_rx_bytes(frame(0x33, bytes([0, 0x53])), stop_t + int(0.001 * NTSC_089), baud=38400)
            s.set_baud(57600)
        elif state["phase"] == "cfm" and bytes(rx_buf) == frame(0x33, bytes([6, 0x53])):
            assert baud == 57600
            rx_buf.clear()
            state["phase"] = "up"
            s.schedule_rx_bytes(frame(0x33, bytes([0, 0x53])), stop_t + int(0.0005 * NTSC_089), baud=57600)
        elif state["phase"] == "query" and bytes(rx_buf) == frame(0x13, bytes([0, 0])):
            assert baud == 57600
            rx_buf.clear()
            reply_payload = bytes([0x00, 0xA0, 0x00, 0x64, 0x00, 0x02, 0x00, 0x03])
            s.schedule_rx_bytes(frame(0x13, reply_payload), stop_t + int(0.0005 * NTSC_089), baud=57600)
        elif state["phase"] == "exit" and bytes(rx_buf) == frame(0x33, bytes([7])):
            assert baud == 57600
            rx_buf.clear()
            state["phase"] = "down"
            s.schedule_rx_bytes(frame(0x33, bytes([0])), stop_t + int(0.0005 * NTSC_089), baud=57600)
            s.set_baud(38400)

    sim.on_tx_byte = pi_576
    sim.call("AVB_INIT")
    sim.call("AVB_LINK_UP", a=0x11, b=0x22, x=0x3344, y=0x5566, u=0x7788)
    assert (sim.cpu.get_cc_value() & 1) == 0, "AVB_LINK_UP 57600 failed (C=1)"
    assert sim.mem.read_byte(syms["AVB_LINK_ACTIVE"]) == 1
    assert sim.cpu.accu_a.value == 0x11 and sim.cpu.accu_b.value == 0x22
    assert sim.cpu.index_x.value == 0x3344 and sim.cpu.index_y.value == 0x5566
    assert sim.cpu.user_stack_pointer.value == 0x7788

    rx_buf.clear()
    sim.tx_bytes.clear()
    for i, v in enumerate(SPRPOS):
        sim.mem.write_byte(DATA + i, v)
    cyc_sprpos = sim.call("AVB_TXBUFF", x=DATA, b=len(SPRPOS), y=0x1234, u=0x5678)
    assert bytes(x[1] for x in sim.tx_bytes) == SPRPOS
    assert all(x[0] == 57600 for x in sim.tx_bytes)
    assert sim.cpu.accu_b.value == 0 and sim.cpu.index_x.value == DATA + len(SPRPOS)
    assert sim.cpu.index_y.value == 0x1234 and sim.cpu.user_stack_pointer.value == 0x5678

    sim.tx_bytes.clear()
    sim.call("do_inline")
    assert bytes(x[1] for x in sim.tx_bytes) == bytes([0xAA, 0x55, 0x12, 0x34])
    assert all(x[0] == 57600 for x in sim.tx_bytes)
    assert sim.cpu.accu_a.value == 0xCA and sim.cpu.accu_b.value == 0xFE

    rx_buf.clear()
    state["phase"] = "query"
    sim.mem.write_byte(DATA, 0)
    sim.mem.write_byte(DATA + 1, 0)
    sim.call("AVB_QUERY", a=0x13, b=2, x=DATA)
    assert (sim.cpu.get_cc_value() & 1) == 0, "AVB_QUERY at 57600 failed"
    assert sim.cpu.accu_a.value == 8
    got = bytes(sim.mem.read_byte(syms["AVB_RX"] + 3 + i) for i in range(8))
    assert got == bytes([0x00, 0xA0, 0x00, 0x64, 0x00, 0x02, 0x00, 0x03]), got

    rx_buf.clear()
    state["phase"] = "exit"
    sim.call("AVB_LINK_DOWN")
    assert (sim.cpu.get_cc_value() & 1) == 0, "AVB_LINK_DOWN 57600 failed"
    assert sim.mem.read_byte(syms["AVB_LINK_ACTIVE"]) == 0

    sim.tx_bytes.clear()
    sim.call("AVB_TXBUFF", x=DATA, b=2)
    assert all(x[0] == 38400 for x in sim.tx_bytes) and len(sim.tx_bytes) == 2

    sim2 = WireCoCo(raw, syms, cyc, NTSC_089, baud=38400)
    buf2 = bytearray()
    def pi_reject(s, baud, b, stop_t):
        buf2.append(b)
        if bytes(buf2) == frame(0x33, bytes([5, 2, 0xE1, 0x00, 0x53])):
            buf2.clear()
            s.schedule_rx_bytes(frame(0x33, bytes([3, 0x53])), stop_t + int(0.001 * NTSC_089), baud=38400)
    sim2.on_tx_byte = pi_reject
    sim2.call("AVB_INIT")
    sim2.call("AVB_LINK_UP")
    assert (sim2.cpu.get_cc_value() & 1) == 1, "Expected C=1 on 57600 reject"
    assert sim2.mem.read_byte(syms["AVB_LINK_ACTIVE"]) == 0
    sim2.tx_bytes.clear()
    for i, v in enumerate(SPRPOS):
        sim2.mem.write_byte(DATA + i, v)
    sim2.call("AVB_TXBUFF", x=DATA, b=len(SPRPOS))
    assert bytes(x[1] for x in sim2.tx_bytes) == SPRPOS and all(x[0] == 38400 for x in sim2.tx_bytes)
    sim2.call("AVB_LINK_DOWN")
    assert (sim2.cpu.get_cc_value() & 1) == 0, "AVB_LINK_DOWN when already at 38400 should return C=0"

    print("PASS 57600 end-to-end (upgrade, TXBUFF, TXINLINE, QUERY, LINK_DOWN, fallback): "
          "7-byte SPRPOS = %d cyc (%.3f ms)" % (cyc_sprpos, cyc_sprpos / NTSC_089 * 1000.0))
    return cyc_sprpos


def test_115200_end_to_end():
    src = """
        include "avbdrv1.asm"
do_inline
        ldb #4
        lbsr AVB_TXINLINE
        fcb $DE,$AD,$BE,$EF
        ldd #$1337
        rts
"""
    raw, syms, lst = assemble(src, defs="FAST equ 1\nAVB_LINK115 equ 1")
    _, cyc = parse_cycles(lst)

    sim = WireCoCo(raw, syms, cyc, NTSC_179, baud=38400)
    rx_buf = bytearray()
    state = {"phase": "caps2"}

    def pi_115(s, baud, b, stop_t):
        rx_buf.append(b)
        if state["phase"] == "caps2" and bytes(rx_buf) == frame(0x0D):
            assert baud == 38400
            rx_buf.clear()
            state["phase"] = "req"
            s.schedule_rx_bytes(frame(0x0D, bytes([0xFF, 0xE0])), stop_t + int(0.001 * NTSC_179), baud=38400)
        elif state["phase"] == "req" and bytes(rx_buf) == frame(0x2C, bytes([1, 0xC2, 0, 2, 0x17, 0x52])):
            assert baud == 38400
            rx_buf.clear()
            state["phase"] = "cfm"
            s.schedule_rx_bytes(frame(0x2C, bytes([0, 1, 0xC2, 0, 0x52])), stop_t + int(0.001 * NTSC_179), baud=38400)
            s.set_baud(115200)
        elif state["phase"] == "cfm" and bytes(rx_buf) == frame(0x2D, bytes([0x52, 0xAD])):
            assert baud == 115200
            rx_buf.clear()
            state["phase"] = "up"
            s.schedule_rx_bytes(frame(0x2D, bytes([0, 1, 0xC2, 0])), stop_t + int(0.0005 * NTSC_179), baud=115200)
        elif state["phase"] == "query" and bytes(rx_buf) == frame(0x13, bytes([0, 0])):
            assert baud == 115200
            rx_buf.clear()
            reply_payload = bytes([0x01, 0x20, 0x00, 0x80, 0x00, 0x04, 0x00, 0x05])
            s.schedule_rx_bytes(frame(0x13, reply_payload), stop_t + int(0.0005 * NTSC_179), baud=115200)
        elif state["phase"] == "exit" and bytes(rx_buf) == frame(0x33, bytes([4])):
            assert baud == 115200
            rx_buf.clear()
            state["phase"] = "down"
            s.schedule_rx_bytes(frame(0x33, bytes([0])), stop_t + int(0.0005 * NTSC_179), baud=115200)
            s.set_baud(38400)

    sim.on_tx_byte = pi_115
    sim.call("AVB_INIT")
    sim.call("AVB_LINK_UP", a=0xAA, b=0xBB, x=0x1122, y=0x3344, u=0x5566)
    assert (sim.cpu.get_cc_value() & 1) == 0, "AVB_LINK_UP 115200 failed (C=1)"
    assert sim.mem.read_byte(syms["AVB_LINK_ACTIVE"]) == 1
    assert sim.cpu.accu_a.value == 0xAA and sim.cpu.accu_b.value == 0xBB
    assert sim.cpu.index_x.value == 0x1122 and sim.cpu.index_y.value == 0x3344
    assert sim.cpu.user_stack_pointer.value == 0x5566

    rx_buf.clear()
    sim.tx_bytes.clear()
    for i, v in enumerate(SPRPOS):
        sim.mem.write_byte(DATA + i, v)
    cyc_sprpos = sim.call("AVB_TXBUFF", x=DATA, b=len(SPRPOS), y=0xABCD, u=0xEF01)
    assert bytes(x[1] for x in sim.tx_bytes) == SPRPOS
    assert all(x[0] == 115200 for x in sim.tx_bytes)
    assert sim.cpu.accu_b.value == 0 and sim.cpu.index_x.value == DATA + len(SPRPOS)
    assert sim.cpu.index_y.value == 0xABCD and sim.cpu.user_stack_pointer.value == 0xEF01

    sim.tx_bytes.clear()
    sim.call("do_inline")
    assert bytes(x[1] for x in sim.tx_bytes) == bytes([0xDE, 0xAD, 0xBE, 0xEF])
    assert all(x[0] == 115200 for x in sim.tx_bytes)
    assert sim.cpu.accu_a.value == 0x13 and sim.cpu.accu_b.value == 0x37

    rx_buf.clear()
    state["phase"] = "query"
    sim.mem.write_byte(DATA, 0)
    sim.mem.write_byte(DATA + 1, 0)
    sim.call("AVB_QUERY", a=0x13, b=2, x=DATA)
    assert (sim.cpu.get_cc_value() & 1) == 0, "AVB_QUERY at 115200 failed"
    assert sim.cpu.accu_a.value == 8
    got = bytes(sim.mem.read_byte(syms["AVB_RX"] + 3 + i) for i in range(8))
    assert got == bytes([0x01, 0x20, 0x00, 0x80, 0x00, 0x04, 0x00, 0x05]), got

    rx_buf.clear()
    state["phase"] = "exit"
    sim.call("AVB_LINK_DOWN")
    assert (sim.cpu.get_cc_value() & 1) == 0, "AVB_LINK_DOWN 115200 failed"
    assert sim.mem.read_byte(syms["AVB_LINK_ACTIVE"]) == 0

    sim.tx_bytes.clear()
    sim.call("AVB_TXBUFF", x=DATA, b=2)
    assert all(x[0] == 38400 for x in sim.tx_bytes) and len(sim.tx_bytes) == 2

    sim2 = WireCoCo(raw, syms, cyc, NTSC_179, baud=38400)
    buf2 = bytearray()
    def pi_nocaps(s, baud, b, stop_t):
        buf2.append(b)
        if bytes(buf2) == frame(0x0D):
            buf2.clear()
            s.schedule_rx_bytes(frame(0x0D, bytes([0xFF, 0xC0])), stop_t + int(0.001 * NTSC_179), baud=38400)
    sim2.on_tx_byte = pi_nocaps
    sim2.call("AVB_INIT")
    sim2.call("AVB_LINK_UP")
    assert (sim2.cpu.get_cc_value() & 1) == 1, "Expected C=1 when CAPS2 $0020 absent"
    assert sim2.mem.read_byte(syms["AVB_LINK_ACTIVE"]) == 0
    assert len(sim2.tx_bytes) == 4, "Should not send $2C when CAPS2 $0020 absent"

    sim3 = WireCoCo(raw, syms, cyc, NTSC_179, baud=38400)
    buf3 = bytearray()
    def pi_rej2c(s, baud, b, stop_t):
        buf3.append(b)
        if bytes(buf3) == frame(0x0D):
            buf3.clear()
            s.schedule_rx_bytes(frame(0x0D, bytes([0xFF, 0xE0])), stop_t + int(0.001 * NTSC_179), baud=38400)
        elif bytes(buf3) == frame(0x2C, bytes([1, 0xC2, 0, 2, 0x17, 0x52])):
            buf3.clear()
            s.schedule_rx_bytes(frame(0x2C, bytes([1, 0, 0x96, 0, 0x52])), stop_t + int(0.001 * NTSC_179), baud=38400)
    sim3.on_tx_byte = pi_rej2c
    sim3.call("AVB_INIT")
    sim3.call("AVB_LINK_UP")
    assert (sim3.cpu.get_cc_value() & 1) == 1, "Expected C=1 on $2C reject"
    assert sim3.mem.read_byte(syms["AVB_LINK_ACTIVE"]) == 0
    sim3.tx_bytes.clear()
    for i, v in enumerate(SPRPOS):
        sim3.mem.write_byte(DATA + i, v)
    sim3.call("AVB_TXBUFF", x=DATA, b=len(SPRPOS))
    assert bytes(x[1] for x in sim3.tx_bytes) == SPRPOS and all(x[0] == 38400 for x in sim3.tx_bytes)

    print("PASS 115200 end-to-end (upgrade, TXBUFF, TXINLINE, QUERY, LINK_DOWN, CAPS2+$2C fallbacks): "
          "7-byte SPRPOS = %d cyc (%.3f ms)" % (cyc_sprpos, cyc_sprpos / NTSC_179 * 1000.0))
    return cyc_sprpos


def measure_38400_baselines():
    rows = []
    for label, defs, hz in (
        ("CoCo 1 (38,400, AVB_COCO1_TIMING=1)", "AVB_COCO1_TIMING equ 1", NTSC_089),
        ("CoCo 2 (38,400, default)", "", NTSC_089),
        ("CoCo 3 (38,400, FAST=1)", "FAST equ 1", NTSC_179),
    ):
        raw, syms, lst = assemble(' include "avbdrv1.asm"\n', defs=defs)
        _, cyc = parse_cycles(lst)
        sim = WireCoCo(raw, syms, cyc, hz, baud=38400)
        sim.call("AVB_INIT")
        for i, v in enumerate(SPRPOS):
            sim.mem.write_byte(DATA + i, v)
        c = sim.call("AVB_TXBUFF", x=DATA, b=len(SPRPOS))
        assert bytes(x[1] for x in sim.tx_bytes) == SPRPOS
        rows.append((label, len(raw), c, c / hz * 1000.0, c / (hz / 60.0) * 100.0))
    return rows


def test_baseline_identity(baseline_path):
    base = Path(baseline_path).resolve()
    for label, defs in (
        ("default", ""),
        ("FAST=1", "FAST equ 1"),
        ("AVB_COCO1_TIMING=1", "AVB_COCO1_TIMING equ 1"),
        ("AVB_MINIMAL=1", "AVB_MINIMAL equ 1"),
        ("FAST=1 + AVB_MINIMAL=1", "FAST equ 1\nAVB_MINIMAL equ 1"),
    ):
        raw_new, _, _ = assemble(' include "avbdrv1.asm"\n', defs=defs)
        raw_old, _, _ = assemble(' include "%s"\n' % base, defs=defs)
        assert raw_new == raw_old, "Default output diverged from baseline for %s!" % label
    print("PASS byte-identical default builds vs %s" % base)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--baseline", type=Path, help="Optional V1.3.0 avbdrv1.asm to verify byte-identity")
    args = ap.parse_args()

    if args.baseline:
        test_baseline_identity(args.baseline)
    test_guards()
    test_static_timing()
    c576 = test_57600_end_to_end()
    c115 = test_115200_end_to_end()
    rows = measure_38400_baselines()

    raw576, _, _ = assemble(' include "avbdrv1.asm"\n', defs="AVB_LINK576 equ 1")
    raw115, _, _ = assemble(' include "avbdrv1.asm"\n', defs="FAST equ 1\nAVB_LINK115 equ 1")
    rows.append(("CoCo 2 (57,600, AVB_LINK576=1)", len(raw576), c576, c576 / NTSC_089 * 1000.0, c576 / (NTSC_089 / 60.0) * 100.0))
    rows.append(("CoCo 3 (115,200, FAST=1 AVB_LINK115=1)", len(raw115), c115, c115 / NTSC_179 * 1000.0, c115 / (NTSC_179 / 60.0) * 100.0))

    print("\n=== MC6809-measured 7-byte SPRPOS (AVB_TXBUFF) ===")
    print("%-40s %6s %7s %8s %7s" % ("Build", "Bytes", "Cycles", "Wall ms", "%60Hz"))
    for label, sz, c, ms, pct in rows:
        print("%-40s %6d %7d %8.3f %6.2f%%" % (label, sz, c, ms, pct))
    print("ALL FAST-LINK TESTS PASSED")


if __name__ == "__main__":
    main()

