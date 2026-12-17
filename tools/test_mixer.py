#!/usr/bin/env python3
"""test_mixer.py - AV_Banger 1.3 mixer: outputs, pan law, speakers, room pan, bus routing.
Builds src/mixer.c (+ tools/mixtest/stubs.c) as a shared library and drives it with ctypes.
  python3 tools/test_mixer.py              # unit tests + bit-identity against the 1.2 mixer (git 954fc20)
  python3 tools/test_mixer.py --ref REV    # compare output 0 with the mixer from another git revision
GPL-2.0-or-later."""
import ctypes as C, math, os, struct, subprocess, sys, tempfile, random

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FAILS = []
def check(name, ok, info=''):
    print(('PASS' if ok else 'FAIL') + '  ' + name + ('  ' + str(info) if info else ''))
    if not ok: FAILS.append(name)

def build(mixer_src, tag):
    d = tempfile.mkdtemp(prefix='avbmix-')
    so = os.path.join(d, f'libmix_{tag}.so')
    subprocess.check_call(['gcc', '-shared', '-fPIC', '-O2', '-Wall', '-Wextra', '-Werror', '-std=gnu11', '-I', os.path.join(ROOT, 'src'),
                           mixer_src, os.path.join(ROOT, 'tools/mixtest/stubs.c'), os.path.join(ROOT, 'src/chmap.c'), '-o', so, '-lm'])
    lib = C.CDLL(so)
    for f in ('test_aux_d_ptr', 'test_aux_d2_ptr', 'test_aux_n_ptr', 'test_sink_ptr'): getattr(lib, f).restype = C.c_void_p
    return lib

def sfx_data(seed, frames, mono=False):
    r = random.Random(seed)
    a = (C.c_int16 * (frames * 2))()
    for k in range(frames):
        v = int(20000 * math.sin(k * 2 * math.pi * (200 + 50 * seed) / 44100)) + r.randint(-500, 500)
        a[2 * k] = v; a[2 * k + 1] = v if mono else int(v * 0.6)
    return a

def load_sfx(lib, idx, data, frames):
    # mixer takes ownership and may free() the old buffer: hand it malloc'ed memory
    libc = C.CDLL(None); libc.malloc.restype = C.c_void_p; libc.malloc.argtypes = [C.c_size_t]
    p = libc.malloc(frames * 4); C.memmove(p, data, frames * 4)
    lib.mixer_set_sfx(idx, C.c_void_p(p), frames)

def render(lib, frames):
    out = (C.c_int16 * (frames * 2))(); lib.mixer_render(out, frames); return bytes(out)

def scenario(lib, new_api):
    """1.2-only calls; the bytes of output 0 must not change in 1.3"""
    lib.test_reset(); lib.mixer_init(44100)
    stream_on = C.c_int.in_dll(lib, 'stream_on'); stream_on.value = 0
    for i, (seed, n, mono) in enumerate([(1, 30000, True), (2, 7000, False), (3, 2000, True)]):
        load_sfx(lib, i + 1, sfx_data(seed, n, mono), n)
    lib.mixer_set_aux(C.c_void_p(lib.test_aux_d_ptr()))
    lib.mixer_add_aux(C.c_void_p(lib.test_aux_d2_ptr()), 1)
    lib.mixer_add_aux(C.c_void_p(lib.test_aux_n_ptr()), 0)
    out = b''
    lib.mixer_play_sfx(-1, 1, 200, 1); lib.mixer_play_sfx(-1, 2, 255, 0); out += render(lib, 4410)
    stream_on.value = 1; lib.mixer_play_sfx_n(5, 3, 180, 0, 1, 1); out += render(lib, 4410)
    lib.mixer_duck(60, 5); out += render(lib, 8820)            # ramped duck
    lib.mixer_set_master(220); lib.mixer_set_voice_vol(5, 90); out += render(lib, 3000)
    for i in range(14): lib.mixer_play_sfx(-1, 1 + i % 3, 255, 0)   # many voices: headroom + limiter
    out += render(lib, 4410)
    lib.mixer_duck(255, 0); lib.mixer_set_mono(1); out += render(lib, 2205)
    lib.mixer_set_mono(0); lib.mixer_set_limiter(0); out += render(lib, 2205)
    lib.mixer_set_limiter(1); lib.mixer_stop_all(); out += render(lib, 1000)
    return out

def identity_test(ref):
    src = subprocess.check_output(['git', '-C', ROOT, 'show', f'{ref}:src/mixer.c'])
    hdr = subprocess.check_output(['git', '-C', ROOT, 'show', f'{ref}:src/mixer.h'])
    d = tempfile.mkdtemp(prefix='avbmixref-')
    open(os.path.join(d, 'mixer.c'), 'wb').write(src); open(os.path.join(d, 'mixer.h'), 'wb').write(hdr)
    for h in ('music.h', 'plat.h', 'events.h'): open(os.path.join(d, h), 'wb').write(open(os.path.join(ROOT, 'src', h), 'rb').read())
    old = build(os.path.join(d, 'mixer.c'), 'old'); new = build(os.path.join(ROOT, 'src/mixer.c'), 'new')
    a = scenario(old, False); b = scenario(new, True)
    nz = sum(1 for i in range(0, len(a), 2) if a[i:i + 2] != b'\0\0')
    check(f'output 0 bit-identical to the {ref} mixer ({len(a) // 4} frames, {nz} non-zero samples)', a == b and nz > 1000,
          '' if a == b else f'first diff at byte {next(i for i in range(len(a)) if a[i] != b[i])}')
    return new

def rms(buf, nch, ch, n=None):
    v = struct.unpack(f'<{len(buf) // 2}h', buf)
    s = [v[k * nch + ch] for k in range(len(v) // nch)][:n]
    return math.sqrt(sum(x * x for x in s) / max(1, len(s)))

def gains(lib, mode, pos, out):
    g = ((C.c_float * 2) * 8)(); lib.mixer_voice_gains(mode, pos, out, g)
    return [(round(g[c][0], 4), round(g[c][1], 4)) for c in range(8)]

def unit_tests(lib):
    lib.test_reset(); lib.mixer_init(44100); lib.test_sink_clear()
    lib.mixer_set_sink(C.c_void_p(lib.test_sink_ptr()))
    C.c_int.in_dll(lib, 'stream_on').value = 0
    # ---- pan law (equal power) on output 0
    g = gains(lib, 0, 0x80, 0); check('pan 80 = the sample\'s own stereo', g[0] == (1.0, 0.0) and g[1] == (0.0, 1.0), g[:2])
    for p in (0x00, 0x40, 0x60, 0xA0, 0xC0, 0xFF):
        g = gains(lib, 0, p, 0); gl, gr = 2 * g[0][0], 2 * g[1][0]
        check(f'pan {p:02X}: equal power (gl^2+gr^2 = 2)', abs(gl * gl + gr * gr - 2) < 1e-3, f'{gl:.3f} {gr:.3f}')
    g = gains(lib, 0, 0x00, 0); check('pan 00 = left only', g[1] == (0.0, 0.0) and g[0][0] > 0.7, g[:2])
    g = gains(lib, 0, 0xFF, 0); check('pan FF = right only', g[0] == (0.0, 0.0) and g[1][0] > 0.7, g[:2])
    # ---- outputs: 1 = USB stereo, 8 = HDMI 7.1 in slot order
    lib.mixer_set_output(1, 2, None); lib.mixer_set_output(8, 8, None)
    check('output nch: 0=2 1=2 8=8 3=0', [lib.mixer_output_nch(o) for o in (0, 1, 8, 3)] == [2, 2, 8, 0])
    lib.mixer_set_output(0, 0, None); check('output 0 can\'t be removed', lib.mixer_output_nch(0) == 2)
    g = gains(lib, 1, 2, 8); check('speaker 2 (LFE) on HDMI: only channel 2', [c for c in range(8) if g[c] != (0.0, 0.0)] == [2], g)
    g = gains(lib, 1, 6, 8); check('speaker 6 (back left) on HDMI: only channel 6', [c for c in range(8) if g[c] != (0.0, 0.0)] == [6], g)
    g = gains(lib, 1, 2, 1); check('speaker 2 (LFE) on a stereo output: centre (both)', g[0] == g[1] and g[0][0] > 0, g[:2])
    g = gains(lib, 1, 4, 1); check('speaker 4 (surround left) on stereo: left only', g[1] == (0.0, 0.0) and g[0][0] > 0, g[:2])
    for ang, want in ((0x00, [3]), (0x40, [5]), (0x80, [6, 7]), (0xC0, [4])):
        g = gains(lib, 2, ang, 8); used = [c for c in range(8) if g[c][0] > 1e-3]
        check(f'room angle {ang:02X} on 7.1 uses speakers {want}', used == want, g)
    g = gains(lib, 2, 0x10, 8); used = [c for c in range(8) if g[c][0] > 1e-3]
    p = sum((2 * g[c][0]) ** 2 for c in used)
    check('room angle 10 (22.5°) between centre and front right, equal power', used == [1, 3] and abs(p - 1) < 1e-3, g)
    g = gains(lib, 2, 0x40, 1); check('room angle 40 on stereo = right', g[0] == (0.0, 0.0) and g[1][0] > 0.6, g[:2])
    # 5.1 USB interface in ALSA order FL FR RL RR FC LFE: role map via role_ch
    rc = (C.c_int8 * 8)(0, 1, 5, 4, 2, 3, -1, -1)
    lib.mixer_set_output(2, 6, rc)
    g = gains(lib, 1, 2, 2); check('LFE on a 5.1 USB interface (ALSA order) = channel 5', [c for c in range(8) if g[c] != (0.0, 0.0)] == [5], g)
    g = gains(lib, 2, 0x80, 2); used = [c for c in range(8) if g[c][0] > 1e-3]
    check('room angle 80 on 5.1 = both surrounds (channels 2, 3)', used == [2, 3], g)
    g = gains(lib, 1, 6, 2); check('back left (6) on 5.1 = its surround left (channel 2)', [c for c in range(8) if g[c] != (0.0, 0.0)] == [2], g)
    g = gains(lib, 1, 3, 1); check('centre (3) on stereo = both sides', g[0] == g[1] and g[0][0] > 0, g[:2])
    lib.mixer_set_output(2, 0, None)
    # ---- multi-output render: sample 1 to output 1 only, sample 2 to HDMI sub, sample 3 to HDMI back-left
    n = 4410
    load_sfx(lib, 1, sfx_data(1, n * 3, True), n * 3); load_sfx(lib, 2, sfx_data(2, n * 3, True), n * 3); load_sfx(lib, 3, sfx_data(3, n * 3, True), n * 3)
    lib.test_sink_clear()
    v1 = lib.mixer_play_at(1, 255, 0, 0x80, 1)
    v2 = lib.mixer_play_at(2, 255, 1, 2, 8)
    v3 = lib.mixer_play_at(3, 255, 1, 6, 8)
    out0 = render(lib, n)
    s1 = bytes(C.string_at(C.addressof(C.c_int16.in_dll(lib, 'sink_buf')) + 1 * 44100 * 8 * 2, n * 2 * 2))
    s8 = bytes(C.string_at(C.addressof(C.c_int16.in_dll(lib, 'sink_buf')) + 8 * 44100 * 8 * 2, n * 8 * 2))
    check('output 0 silent (nothing routed there)', rms(out0, 2, 0) == 0 and rms(out0, 2, 1) == 0)
    check('output 1 got sample 1 (both channels)', rms(s1, 2, 0) > 3000 and rms(s1, 2, 1) > 3000, f'{rms(s1, 2, 0):.0f}')
    r8 = [rms(s8, 8, c) for c in range(8)]
    check('HDMI: sub (2) and back left (6) at the same time, nothing else', r8[2] > 3000 and r8[6] > 3000 and all(r8[c] == 0 for c in (0, 1, 3, 4, 5, 7)), [round(x) for x in r8])
    # ---- FF = all present outputs, move voice, unplug
    lib.mixer_stop_all(); lib.test_sink_clear()
    v = lib.mixer_play_at(1, 255, 0, 0x00, 0xFF); out0 = render(lib, 2205)
    s1 = bytes(C.string_at(C.addressof(C.c_int16.in_dll(lib, 'sink_buf')) + 1 * 44100 * 8 * 2, 2205 * 4))
    s8 = bytes(C.string_at(C.addressof(C.c_int16.in_dll(lib, 'sink_buf')) + 8 * 44100 * 8 * 2, 2205 * 16))
    check('out FF, pan 00: left of output 0, output 1 and HDMI front left', rms(out0, 2, 0) > 3000 and rms(out0, 2, 1) == 0 and rms(s1, 2, 0) > 3000
          and rms(s8, 8, 0) > 3000 and rms(s8, 8, 1) == 0)
    lib.mixer_set_voice_out(v, 1); lib.test_sink_clear(); out0 = render(lib, 2205)
    s1 = bytes(C.string_at(C.addressof(C.c_int16.in_dll(lib, 'sink_buf')) + 1 * 44100 * 8 * 2, 2205 * 4))
    check('3A move to output 1: output 0 silent, output 1 plays', rms(out0, 2, 0) == 0 and rms(s1, 2, 0) > 3000)
    lib.mixer_set_output(1, 0, None); lib.test_sink_clear(); out0 = render(lib, 2205)
    check('unplugged output: voice dropped silently, nothing sent', (C.c_uint32 * 9).in_dll(lib, 'sink_frames')[1] == 0)
    lib.mixer_set_output(1, 2, None); lib.test_sink_clear(); render(lib, 441)
    check('re-plugged output: the still-running voice is heard again', rms(bytes(C.string_at(C.addressof(C.c_int16.in_dll(lib, 'sink_buf')) + 1 * 44100 * 8 * 2, 441 * 4)), 2, 0) > 1000)
    # ---- bus routing
    lib.mixer_stop_all(); lib.test_sink_clear()
    lib.mixer_set_aux(C.c_void_p(lib.test_aux_d_ptr())); lib.mixer_add_aux_bus(C.c_void_p(lib.test_aux_n_ptr()), 0, 5)
    out0 = render(lib, 2205); check('buses on output 0 by default', rms(out0, 2, 0) > 2000 and rms(out0, 2, 1) > 2000)
    lib.mixer_route_bus(3, 8); lib.test_sink_clear(); out0 = render(lib, 2205)
    s8 = bytes(C.string_at(C.addressof(C.c_int16.in_dll(lib, 'sink_buf')) + 8 * 44100 * 8 * 2, 2205 * 16))
    check('3B live MIDI bus -> HDMI front L/R; live chips stay on 0', rms(s8, 8, 0) > 2000 and rms(out0, 2, 0) == 0 and rms(out0, 2, 1) > 2000
          and rms(s8, 8, 2) == 0, [round(rms(s8, 8, c)) for c in range(8)])
    check('bus route readback', lib.mixer_bus_route(3) == 8 and lib.mixer_bus_route(5) == 0)
    lib.mixer_route_bus(0, 1); check('3B bus 0 = all buses', all(lib.mixer_bus_route(b) == 1 for b in range(1, 6)))
    lib.mixer_route_bus(3, 9); check('3B to a bad output is ignored', lib.mixer_bus_route(3) == 1)
    # ---- 1.4 multi-route: a set of outputs per bus (24 bus mask; 3B bus FF = all wired outputs)
    def sink(o, nf): return bytes(C.string_at(C.addressof(C.c_int16.in_dll(lib, 'sink_buf')) + o * 44100 * 8 * 2, nf * 2 * lib.mixer_output_nch(o)))
    lib.mixer_route_bus(0, 0); check('3B 0 0 -> every bus mask 0001', all(lib.mixer_bus_route_mask(b) == 1 for b in range(1, 6)))
    lib.mixer_route_bus_mask(3, 0x0101); lib.test_sink_clear(); out0 = render(lib, 2205); s8 = sink(8, 2205)
    check('24 3 0101: live MIDI on output 0 AND HDMI', rms(out0, 2, 0) > 2000 and rms(s8, 8, 0) > 2000 and rms(s8, 8, 2) == 0, [round(rms(out0, 2, 0)), round(rms(s8, 8, 0))])
    check('24 readback: mask 0101, 1.3 view = lowest output 0', lib.mixer_bus_route_mask(3) == 0x0101 and lib.mixer_bus_route(3) == 0)
    # live chips (aux_n): the output-0 fast path gives the same bytes as the multi-route path
    lib.mixer_route_bus(0, 0); lib.test_reset(); lib.test_sink_clear(); a0 = render(lib, 2205)
    lib.mixer_route_bus_mask(5, 0x0003); lib.test_reset(); lib.test_sink_clear(); b0 = render(lib, 2205); s1 = sink(1, 2205)
    check('24 5 0003: live chips on 0 and 1, output 0 byte-identical to the 1-output fast path', a0 == b0 and rms(s1, 2, 1) > 2000 and rms(s1, 2, 0) == 0,
          [round(rms(s1, 2, c)) for c in range(2)])
    lib.mixer_route_bus_mask(5, 0); check('24 with mask 0 is ignored', lib.mixer_bus_route_mask(5) == 3)
    lib.mixer_route_bus_mask(6, 1); check('24 to a bad bus is ignored', lib.mixer_bus_route_mask(5) == 3)
    lib.mixer_route_bus_mask(5, 0x0E00); check('24: bits 9-14 are dropped (no output there) -> ignored', lib.mixer_bus_route_mask(5) == 3)
    # 255 = every present wired output; Bluetooth (music-only) left out unless named
    lib.mixer_set_output(5, 2, None); lib.mixer_set_out_music_only(5, 1)
    lib.mixer_route_bus(0, 255); lib.test_sink_clear(); out0 = render(lib, 2205); s1, s8, s5 = sink(1, 2205), sink(8, 2205), sink(5, 2205)
    check('3B 0 FF: all wired outputs (0, 1, HDMI) play both buses', all(rms(x, nc, c) > 2000 for x, nc in ((out0, 2), (s1, 2), (s8, 8)) for c in (0, 1))
          and lib.mixer_bus_route(2) == 255 and lib.mixer_bus_route_mask(2) == 0x8000)
    check('3B 0 FF: Bluetooth (music-only) left out', rms(s5, 2, 0) == 0 and rms(s5, 2, 1) == 0, [round(rms(s5, 2, c)) for c in range(2)])
    lib.mixer_route_bus_mask(3, 0x8020); lib.test_sink_clear(); render(lib, 2205); s5 = sink(5, 2205)
    check('24 3 8020: all wired + Bluetooth named -> BT gets live MIDI', rms(s5, 2, 0) > 2000 and rms(s5, 2, 1) < 0.6 * rms(s5, 2, 0), [round(rms(s5, 2, c)) for c in range(2)])
    lib.mixer_set_output(2, 2, None); lib.test_sink_clear(); render(lib, 2205); s2 = sink(2, 2205)
    check('FF route: a USB DAC plugged in later joins automatically', rms(s2, 2, 0) > 2000 and rms(s2, 2, 1) > 2000)
    lib.mixer_set_output(2, 0, None); lib.mixer_set_output(5, 0, None); lib.mixer_set_out_music_only(5, 0)
    # stream + duck path: the stream bus on 0 and 1, ducked and not ducked
    lib.mixer_route_bus(0, 8); lib.mixer_route_bus_mask(1, 0x0003); stream = C.c_int.in_dll(lib, 'stream_on'); stream.value = 1
    lib.test_sink_clear(); out0 = render(lib, 2205); s1 = sink(1, 2205)
    r0, r1 = rms(out0, 2, 0), rms(s1, 2, 0)
    check('24 1 0003: stream on output 0 and USB 1, same level', r1 > 2000 and abs(r0 - r1) < 0.02 * r0, [round(r0), round(r1)])
    lib.mixer_duck(60, 0); render(lib, 2205); lib.test_sink_clear(); out0 = render(lib, 2205); s1 = sink(1, 2205)
    check('ducked stream: still on both outputs, both lower', 200 < rms(s1, 2, 0) < r1 and 200 < rms(out0, 2, 0) < r0, [round(rms(out0, 2, 0)), round(rms(s1, 2, 0))])
    lib.mixer_duck(255, 0); stream.value = 0; lib.mixer_route_bus(0, 1)
    # ---- output volumes
    lib.mixer_route_bus(0, 0); lib.test_sink_clear(); lib.mixer_set_limiter(0)
    lib.mixer_play_at(1, 255, 0, 0x80, 1); lib.mixer_set_out_gain(1, 255, 0)
    render(lib, 2205); s1 = bytes(C.string_at(C.addressof(C.c_int16.in_dll(lib, 'sink_buf')) + 1 * 44100 * 8 * 2, 2205 * 4))
    check('0F out 1 255 0: right channel muted', rms(s1, 2, 0) > 3000 and rms(s1, 2, 1) == 0)
    lib.mixer_set_spk_gain(8, 2, 0); lib.mixer_stop_all(); lib.test_sink_clear(); lib.mixer_play_at(2, 255, 1, 2, 8); render(lib, 2205)
    s8 = bytes(C.string_at(C.addressof(C.c_int16.in_dll(lib, 'sink_buf')) + 8 * 44100 * 8 * 2, 2205 * 16))
    check('3E HDMI speaker 2 volume 0 mutes the sub', rms(s8, 8, 2) == 0)
    lib.mixer_set_limiter(1)

def place_tests(lib):
    """1.4 bus placement (25 bus mode pos): room angle, one speaker, a set of speakers, reset"""
    lib.test_reset(); lib.mixer_init(44100); lib.test_sink_clear()
    lib.mixer_set_sink(C.c_void_p(lib.test_sink_ptr()))
    C.c_int.in_dll(lib, 'stream_on').value = 0
    lib.mixer_set_output(1, 2, None); lib.mixer_set_output(8, 8, None)
    rc = (C.c_int8 * 8)(0, 1, 5, 4, 2, 3, -1, -1); lib.mixer_set_output(2, 6, rc)   # 5.1 in ALSA order
    lib.mixer_set_output(3, 1, None)                                                 # a mono output
    def bg(mode, pos, out):
        g = ((C.c_float * 2) * 8)(); lib.mixer_bus_gains(mode, pos, out, g)
        return [(round(g[c][0], 4), round(g[c][1], 4)) for c in range(8)]
    def used(g, s): return [c for c in range(8) if g[c][s] > 1e-3]
    def pw(g, s): return sum(g[c][s] ** 2 for c in range(8))
    Z = (0.0, 0.0)
    front8 = bg(0, 0, 8)
    check('bus front on 7.1: L -> FL, R -> FR only', front8[0] == (1.0, 0.0) and front8[1] == (0.0, 1.0) and all(x == Z for x in front8[2:]), front8)
    check('bus room 00 on 7.1 = front exactly', bg(1, 0x00, 8) == front8, bg(1, 0, 8))
    g = bg(1, 0x80, 8); check('bus room 80 (behind) on 7.1: L -> back left (6), R -> back right (7), left kept left',
                              g[6] == (1.0, 0.0) and g[7] == (0.0, 1.0) and used(g, 0) == [6] and used(g, 1) == [7], g)
    g = bg(1, 0x40, 8); check('bus room 40 (right) on 7.1: L between FR and SR, R between SR and BR, equal power',
                              used(g, 0) == [1, 5] and used(g, 1) == [5, 7] and abs(pw(g, 0) - 1) < 1e-3 and abs(pw(g, 1) - 1) < 1e-3, g)
    g = bg(1, 0xC0, 8); check('bus room C0 (left) on 7.1: only left speakers (FL, SL, BL)', set(used(g, 0) + used(g, 1)) <= {0, 4, 6} and pw(g, 0) > 0.99, g)
    for ang in range(0, 256, 8):
        g = bg(1, ang, 8)
        if not (abs(pw(g, 0) - 1) < 1e-3 and abs(pw(g, 1) - 1) < 1e-3 and g[2] == Z):
            check(f'bus room {ang:02X} on 7.1: each side equal power, never the sub', False, g); break
    else: check('bus room 00-F8 on 7.1: each side equal power, never the sub', True)
    g = bg(1, 0x80, 2); check('bus room 80 on 5.1 (ALSA order): L mostly surround left (ch 2), R mostly surround right (ch 3)',
                              g[2][0] > 0.9 and g[3][1] > 0.9 and g[2][1] < 0.5 and g[3][0] < 0.5 and g[0] == Z and g[1] == Z, g)
    g = bg(2, 2, 8); check('bus speaker 2: (L+R)/2 on the sub only', used(g, 0) == [2] and g[2] == (0.5, 0.5), g)
    g = bg(2, 6, 2); check('bus speaker 6 (back left) on 5.1 -> surround left (ch 2)', used(g, 0) == [2] and g[2] == (0.5, 0.5), g)
    check('bus speaker set with one speaker = that speaker', bg(3, 0x04, 8) == bg(2, 2, 8))
    g = bg(3, 0xFB, 8); check('bus fill FB on 7.1: L on FL SL BL, R on FR SR BR, centre (L+R)/2, no sub',
                              used(g, 0) == [0, 3, 4, 6] and used(g, 1) == [1, 3, 5, 7] and g[3] == (0.5, 0.5) and g[2] == Z and g[4] == (1.0, 0.0) and g[7] == (0.0, 1.0), g)
    g = bg(3, 0xFF, 8); check('bus fill FF: + sub (L+R)/2', g[2] == (0.5, 0.5), g)
    g = bg(3, 0xFB, 2); check('bus fill on 5.1: FL SL / FR SR + centre, no sub', used(g, 0) == [0, 2, 4] and used(g, 1) == [1, 3, 4] and g[5] == Z, g)
    g = bg(3, 0xC0, 2); check('bus speakers BL+BR on 5.1 -> the surrounds', g[2] == (1.0, 0.0) and g[3] == (0.0, 1.0) and g[0] == Z, g)
    # one-side masks never drop a channel: stereo along the front-back axis, or (L+R)/2
    g = bg(3, 0xA0, 8); check('mask SR+BR (one side): L -> side right (5), R -> back right (7), nothing else',
                              g[5] == (1.0, 0.0) and g[7] == (0.0, 1.0) and used(g, 0) == [5] and used(g, 1) == [7], g)
    g = bg(3, 0x41, 8); check('mask FL+BL (one side): L -> front left (0), R -> back left (6)', g[0] == (1.0, 0.0) and g[6] == (0.0, 1.0) and used(g, 0) == [0] and used(g, 1) == [6], g)
    g = bg(3, 0xA2, 8); check('mask FR+SR+BR: L -> FR, (L+R)/2 -> SR, R -> BR', g[1] == (1.0, 0.0) and g[5] == (0.5, 0.5) and g[7] == (0.0, 1.0) and used(g, 0) == [1, 5] and used(g, 1) == [5, 7], g)
    g = bg(3, 0x52, 8); check('mask FR+SL+BL: mixed sides unchanged (FR R, SL/BL L)', g[1] == (0.0, 1.0) and g[4] == (1.0, 0.0) and g[6] == (1.0, 0.0), g)
    g = bg(3, 0x0A, 8); check('mask FR+C (one side speaker): (L+R)/2 on both, no channel lost', g[1] == (0.5, 0.5) and g[3] == (0.5, 0.5) and used(g, 0) == [1, 3], g)
    g = bg(3, 0x0C, 8); check('mask sub+C: (L+R)/2 on both', g[2] == (0.5, 0.5) and g[3] == (0.5, 0.5) and used(g, 0) == [2, 3], g)
    g = bg(3, 0xA4, 8); check('mask sub+SR+BR: L SR, R BR, sub (L+R)/2', g[5] == (1.0, 0.0) and g[7] == (0.0, 1.0) and g[2] == (0.5, 0.5), g)
    g = bg(3, 0xA0, 2); check('mask SR+BR on 5.1 (both map to SR): (L+R)/2 on SR (ch 3)', g[3] == (0.5, 0.5) and used(g, 0) == [3], g)
    g = bg(3, 0x22, 2); check('mask FR+SR on 5.1: L -> FR (ch 1), R -> SR (ch 3)', g[1] == (1.0, 0.0) and g[3] == (0.0, 1.0), g)
    g = bg(3, 0xA0, 1); check('mask SR+BR on stereo: both channels folded right', g[0] == Z and g[1][0] > 0.7 and g[1][1] > 0.7, g[:2])
    g = bg(3, 0x0A, 1); check('mask FR+C on stereo: (L+R)/2 on the right', g[0] == Z and g[1] == (0.5, 0.5), g[:2])
    g = bg(3, 0x30, 8); check('mask SL+SR (mixed, side pair): unchanged L/R', g[4] == (1.0, 0.0) and g[5] == (0.0, 1.0), g)
    front1 = bg(0, 0, 1)
    check('stereo output: room 00 and 80 keep the plain stereo', bg(1, 0, 1) == front1 and bg(1, 0x80, 1) == front1 and front1[0] == (1.0, 0.0), [bg(1, 0x80, 1)[:2]])
    g = bg(1, 0x40, 1); check('stereo output: room 40 = both channels on the right', g[0] == Z and g[1] == (1.0, 1.0), g[:2])
    g = bg(1, 0xC0, 1); check('stereo output: room C0 = both channels on the left', g[1] == Z and g[0] == (1.0, 1.0), g[:2])
    g = bg(1, 0x20, 1); check('stereo output: room 20 = image squeezed to the right, L partly left', g[0][0] > 0 and g[1][1] == 1.0 and g[0][1] == 0, g[:2])
    check('stereo output: fill FB = plain stereo', bg(3, 0xFB, 1) == front1)
    g = bg(2, 4, 1); check('stereo output: speaker 4 (surround left) -> left only', g[1] == Z and g[0][0] > 0, g[:2])
    g = bg(3, 0x50, 1); check('stereo output: speakers SL+BL (none there) -> folded onto the left', g[1] == Z and g[0][0] > 0.7, g[:2])
    for m, p in ((1, 0x80), (2, 2), (3, 0xFB)):
        g = bg(m, p, 3)
        if g[0] != (0.5, 0.5) or any(x != Z for x in g[1:]): check(f'mono output: placement {m} {p:02X} -> (L+R)/2', False, g); break
    else: check('mono output: every placement -> (L+R)/2', True)
    # ---- set / read back / validation
    lib.mixer_place_bus(2, 1, 0x80); lib.mixer_place_bus(4, 3, 0xFB)
    check('place readback: bus 2 = 0180, bus 4 = 03FB, others 0', [lib.mixer_bus_place(b) for b in range(1, 6)] == [0, 0x180, 0, 0x3FB, 0])
    for bad in ((2, 4, 0), (2, 2, 8), (2, 3, 0), (6, 1, 0x40)): lib.mixer_place_bus(*bad)
    check('place: bad mode / speaker 8 / empty set / bus 6 are ignored', [lib.mixer_bus_place(b) for b in range(1, 6)] == [0, 0x180, 0, 0x3FB, 0])
    lib.mixer_place_bus(0, 2, 2); check('place bus 0 = every bus', all(lib.mixer_bus_place(b) == 0x202 for b in range(1, 6)))
    lib.mixer_place_bus(0, 0, 0x55); check('place front (pos ignored) = reset to 0', all(lib.mixer_bus_place(b) == 0 for b in range(1, 6)))
    # ---- render: live MIDI (bus 3, ducked aux) and live chips (bus 5, dry) on HDMI
    def sink(o, nf): return bytes(C.string_at(C.addressof(C.c_int16.in_dll(lib, 'sink_buf')) + o * 44100 * 8 * 2, nf * 2 * lib.mixer_output_nch(o)))
    lib.mixer_set_aux(C.c_void_p(lib.test_aux_d_ptr())); lib.mixer_add_aux_bus(C.c_void_p(lib.test_aux_n_ptr()), 0, 5)
    def take(n=2205):
        lib.test_reset(); lib.test_sink_clear(); o0 = render(lib, n); return o0, sink(8, n)
    lib.mixer_route_bus_mask(3, 0x0101); lib.mixer_route_bus_mask(5, 0x0100)
    o0_ref, s8_ref = take()
    r = [round(rms(s8_ref, 8, c)) for c in range(8)]
    check('default: live MIDI + chips on HDMI front L/R only', r[0] > 2000 and r[1] > 2000 and all(x == 0 for x in r[2:]), r)
    lib.mixer_place_bus(3, 1, 0x80); o0, s8 = take(); r = [round(rms(s8, 8, c)) for c in range(8)]
    check('25 03 01 80: live MIDI from behind (BL/BR), live chips still front R', r[6] > 2000 and r[7] > 1000 and r[0] == 0 and r[1] > 1000 and r[2] == r[3] == r[4] == r[5] == 0, r)
    check('... and the jack (output 0, stereo) keeps the plain stereo, byte-identical', o0 == o0_ref)
    lib.mixer_place_bus(5, 2, 2); o0, s8 = take(); r = [round(rms(s8, 8, c)) for c in range(8)]
    check('25 05 02 02: live chips on the sub only', r[2] > 1000 and r[1] == 0 and r[6] > 2000, r)
    lib.mixer_place_bus(3, 3, 0xFB); lib.mixer_place_bus(5, 0, 0); o0, s8 = take(); r = [round(rms(s8, 8, c)) for c in range(8)]
    check('25 03 03 FB: live MIDI on every speaker but the sub', all(r[c] > 1000 for c in (0, 1, 3, 4, 5, 6, 7)) and r[2] == 0, r)
    lib.mixer_place_bus(0, 0, 0); o0, s8 = take()
    check('25 00 00 00: reset -> HDMI and jack byte-identical to never placed', o0 == o0_ref and s8 == s8_ref)
    # live chips on output 0 only, placed on the left surround: the in-place fast path must step aside
    lib.mixer_route_bus(0, 0); lib.mixer_place_bus(5, 2, 4); o0, _ = take()
    lib.mixer_route_bus_mask(3, 0x0100); o0, _ = take()
    check('live chips on output 0 only, speaker 4 -> left channel only (fast path off)', rms(o0, 2, 0) > 1000 and rms(o0, 2, 1) == 0, [round(rms(o0, 2, c)) for c in range(2)])
    lib.mixer_place_bus(0, 0, 0); lib.mixer_route_bus(0, 0)
    # stream bus ducked and placed: front pair silent, back pair ducked
    stream = C.c_int.in_dll(lib, 'stream_on'); stream.value = 1
    lib.mixer_route_bus(0, 8); lib.mixer_place_bus(1, 1, 0x80); lib.mixer_place_bus(3, 1, 0x80)
    o0, s8 = take(); full = rms(s8, 8, 6)
    lib.mixer_duck(60, 0); o0, s8 = take(); r = [round(rms(s8, 8, c)) for c in range(8)]
    check('ducked stream + MIDI from behind: back pair lower but there, front pair still silent', 200 < r[6] < full and r[7] > 200 and r[0] == 0, [round(full)] + r)
    lib.mixer_place_bus(3, 0, 0); o0, s8 = take(); r = [round(rms(s8, 8, c)) for c in range(8)]
    check('ducked: MIDI back to front while the stream stays behind (mixed paths)', r[0] > 200 and r[6] > 200, r)
    lib.mixer_duck(255, 0); stream.value = 0; lib.mixer_place_bus(0, 0, 0); lib.mixer_route_bus(0, 0)

def mc_tests(lib):
    """1.4 multichannel music on the stream bus: each channel on its speaker, downmix on stereo, routes/volume/duck
    apply, bus placement does not (chmap.c; the decoders are covered by tools/test_multichannel.py)"""
    lib.test_reset(); lib.mixer_init(44100); lib.test_sink_clear(); lib.mixer_set_limiter(0)
    lib.mixer_set_sink(C.c_void_p(lib.test_sink_ptr())); lib.mixer_set_output(8, 8, None)
    val = (C.c_int16 * 8).in_dll(lib, 'stream_mc_val'); pos = (C.c_uint8 * 8).in_dll(lib, 'stream_mc_pos')
    FL, FR, FC, LFE, BL, BR, SL, SR = 0, 1, 2, 3, 4, 5, 9, 10
    P = [FL, FR, FC, LFE, BL, BR, SL, SR]; V = [1000, 2000, 3000, 4000, 5000, 6000, 7000, 8000]
    for i in range(8): pos[i] = P[i]; val[i] = V[i]
    C.c_int.in_dll(lib, 'stream_mc').value = 8; C.c_int.in_dll(lib, 'stream_on').value = 1
    lib.mixer_route_bus_mask(1, 0x0101)
    def frame(n=64):
        lib.test_sink_clear(); o0 = render(lib, n)
        s8 = struct.unpack('<8h', C.string_at(C.addressof(C.c_int16.in_dll(lib, 'sink_buf')) + 8 * 44100 * 8 * 2 + 16 * (n - 1), 16))
        return list(struct.unpack('<2h', o0[-4:])), list(s8)
    o0, s8 = frame()
    check('7.1 music on 7.1 (roles FL FR LFE FC SL SR BL BR): each channel on its speaker', s8 == [1000, 2000, 4000, 3000, 7000, 8000, 5000, 6000], s8)
    m3, lf = 0.70710678, 0.31622777; L = 1000 + m3 * 3000 + lf * 4000 + m3 * 5000 + m3 * 7000; R = 2000 + m3 * 3000 + lf * 4000 + m3 * 6000 + m3 * 8000
    k = 1.41421356 / (1 + 3 * m3 + lf)
    check('... and on the stereo jack: ITU downmix with +3 dB headroom cap', abs(o0[0] - L * k) <= 1 and abs(o0[1] - R * k) <= 1, (o0, round(L * k), round(R * k)))
    lib.mixer_place_bus(1, 1, 0x80); o0b, s8b = frame()
    check('bus placement does not move multichannel music', s8b == s8 and o0b == o0)
    lib.mixer_place_bus(0, 0, 0)
    lib.mixer_set_music_vol(128); o0b, s8b = frame()
    check('music volume scales every channel', all(abs(a - b * 129 / 256) <= 1 for a, b in zip(s8b, s8)), s8b)
    lib.mixer_set_music_vol(255)
    lib.mixer_duck(60, 0); o0b, s8b = frame(2205)
    check('duck applies to multichannel music', all(0 < a < b for a, b in zip(s8b, s8)), s8b)
    lib.mixer_duck(255, 0); frame(2205)
    lib.mixer_route_bus_mask(1, 0x0001); o0b, s8b = frame()
    check('route: stream on output 0 only -> HDMI silent, jack has the downmix', s8b == [0] * 8 and o0b == o0, (o0b, s8b))
    lib.mixer_route_bus_mask(1, 0x0101)
    rc = (C.c_int8 * 8)(0, 1, 5, 4, 2, 3, -1, -1); lib.mixer_set_output(8, 6, rc)        # 5.1 in ALSA order
    lib.test_sink_clear(); render(lib, 64)
    s6 = list(struct.unpack('<6h', C.string_at(C.addressof(C.c_int16.in_dll(lib, 'sink_buf')) + 8 * 44100 * 8 * 2 + 12 * 63, 12)))
    want = [1000, 2000, round(m3 * (5000 + 7000)), round(m3 * (6000 + 8000)), 3000, 4000]
    check('7.1 music on 5.1 (ALSA FL FR RL RR FC LFE): side + back folded at -3 dB', all(abs(a - b) <= 1 for a, b in zip(s6, want)), (s6, want))
    for i in range(6): pos[i] = P[i]
    C.c_int.in_dll(lib, 'stream_mc').value = 6; lib.mixer_set_output(8, 8, None)
    o0, s8 = frame()
    check('5.1 music on 7.1: surrounds on the side pair, back pair silent', s8 == [1000, 2000, 4000, 3000, 5000, 6000, 0, 0], s8)
    C.c_int.in_dll(lib, 'stream_mc').value = 0; C.c_int.in_dll(lib, 'stream_on').value = 0; lib.mixer_set_limiter(1)

def sound_tests(lib):
    """1.4 sound (CAPS2 0800): SFX bus volume (08 06 v), bus balance (frame 14), sfx busy count (frame 15)"""
    lib.test_reset(); lib.mixer_init(44100); lib.mixer_set_limiter(0)
    lib.mixer_bus_pan.restype = C.c_uint8; lib.mixer_sfx_vol.restype = C.c_uint8
    stream_on = C.c_int.in_dll(lib, 'stream_on'); stream_on.value = 0
    load_sfx(lib, 1, sfx_data(1, 30000, True), 30000); load_sfx(lib, 2, sfx_data(2, 7000, False), 7000)
    def shot(n=441):
        lib.mixer_stop_all(); lib.mixer_play_sfx(0, 1, 200, 0); return struct.unpack(f'<{2 * n}h', render(lib, n))
    ref = shot()
    check('SFX defaults: volume 255, balance centre', lib.mixer_sfx_vol() == 255 and lib.mixer_bus_pan(6) == 128 and lib.mixer_bus_pan(1) == 128)
    lib.mixer_set_sfx_vol(128); half = shot()
    check('VOL 6 (08 06 80): every sfx voice at 129/256', all(abs(a - b * 129 / 256) <= 2 for a, b in zip(half, ref)) and max(map(abs, half)) > 1000, max(abs(a - b * 129 / 256) for a, b in zip(half, ref)))
    lib.mixer_set_sfx_vol(0); check('SFX bus volume 0: silent', not any(shot()))
    lib.mixer_set_sfx_vol(255); check('SFX bus volume back to 255: bit-identical again', shot() == ref)
    lib.mixer_set_bus_pan(6, 0); l = shot()
    check('BUSPAN 6,0: sfx left only, left unchanged', l[0::2] == ref[0::2] and not any(l[1::2]))
    lib.mixer_set_bus_pan(6, 255); r = shot()
    check('BUSPAN 6,255: sfx right only, right unchanged', r[1::2] == ref[1::2] and not any(r[0::2]))
    lib.mixer_set_bus_pan(6, 64); q = shot()
    check('BUSPAN 6,64: right at half, left unchanged', q[0::2] == ref[0::2] and all(abs(a - b / 2) <= 2 for a, b in zip(q[1::2], ref[1::2])), max(abs(a - b / 2) for a, b in zip(q[1::2], ref[1::2])))
    lib.mixer_set_bus_pan(6, 128); check('BUSPAN 6,128: centre is bit-identical', shot() == ref)
    lib.mixer_set_output(1, 2, None); lib.mixer_stop_all(); lib.mixer_play_at(1, 200, 0, 0x80, 0xFF)
    lib.mixer_set_bus_pan(6, 0); o = struct.unpack('<882h', render(lib, 441))
    check('BUSPAN 6 also on the 1.3 voice path (pan, all outputs)', any(o[0::2]) and not any(o[1::2]))
    lib.mixer_set_bus_pan(6, 128); lib.mixer_set_output(1, 0, None); lib.mixer_stop_all()
    # buses: live MIDI (aux, bus 3), live chips (bus 5, right channel only), stream (bus 1)
    lib.mixer_set_aux(C.c_void_p(lib.test_aux_d_ptr())); bus = struct.unpack('<882h', render(lib, 441))
    lib.mixer_set_bus_pan(3, 0); b0 = struct.unpack('<882h', render(lib, 441))
    check('BUSPAN 3,0: live MIDI bus left only', any(b0[0::2]) and not any(b0[1::2]) and any(bus[1::2]))
    lib.mixer_set_bus_pan(3, 128)
    lib.mixer_add_aux_bus(C.c_void_p(lib.test_aux_n_ptr()), 0, 5); lib.mixer_set_bus_pan(3, 0); lib.mixer_set_bus_pan(5, 0)
    b1 = struct.unpack('<882h', render(lib, 441))
    check('BUSPAN 5,0: live chips (right-only source) silenced; MIDI still left', not any(b1[1::2]) and any(b1[0::2]))
    lib.mixer_set_bus_pan(0, 128); check('BUSPAN 0,128 = every bus 1-6 back to centre', all(lib.mixer_bus_pan(b) == 128 for b in range(1, 7)))
    lib.mixer_set_bus_pan(0, 255); check('BUSPAN 0,255 = every bus', all(lib.mixer_bus_pan(b) == 255 for b in range(1, 7)))
    lib.mixer_set_bus_pan(7, 0); check('bus 7 ignored', lib.mixer_bus_pan(7) == 128 and lib.mixer_bus_pan(6) == 255)
    lib.mixer_set_bus_pan(0, 128)
    lib = build(os.path.join(ROOT, 'src/mixer.c'), 'sound2')          # fresh: no aux sources, only the stream
    lib.test_reset(); lib.mixer_init(44100); lib.mixer_set_limiter(0)
    stream_on = C.c_int.in_dll(lib, 'stream_on'); stream_on.value = 1
    s1 = struct.unpack('<882h', render(lib, 441)); lib.mixer_set_bus_pan(1, 255); s2 = struct.unpack('<882h', render(lib, 441))
    check('BUSPAN 1,255: stream music right only', any(s1[0::2]) and not any(s2[0::2]) and any(s2[1::2]), (s1[:6], s2[:6]))
    lib.mixer_set_bus_pan(1, 128); stream_on.value = 0
    # busy counts (WAIT SFX)
    load_sfx(lib, 1, sfx_data(1, 30000, True), 30000); load_sfx(lib, 2, sfx_data(2, 7000, False), 7000)
    lib.mixer_sfx_busy.argtypes = [C.c_int, C.POINTER(C.c_uint)]
    def busy(s): lp = C.c_uint(); n = lib.mixer_sfx_busy(s, C.byref(lp)); return n, lp.value
    lib.mixer_stop_all(); check('nothing playing: busy 0', busy(-1) == (0, 0))
    lib.mixer_play_sfx(-1, 1, 200, 0); lib.mixer_play_sfx(-1, 1, 200, 0); lib.mixer_play_sfx(-1, 2, 200, 1)
    check('busy: sfx 1 twice once, sfx 2 looping', busy(1) == (2, 0) and busy(2) == (0, 1) and busy(-1) == (2, 1) and busy(9) == (0, 0),
          [busy(1), busy(2), busy(-1)])
    render(lib, 30001); check('one-shots end by themselves, the loop does not', busy(1) == (0, 0) and busy(-1) == (0, 1))
    lib.mixer_stop_all()

def song_bus_tests(lib):
    """REV-14: the song bus (BUSR_SONG = 2, registered like main_linux.c does) takes BUSPAN 2 / 0 as exactly as bus 3: hard left
    silences the right side, hard right the left, 64 / 192 halve the far side, with a second output present, ducked and not."""
    lib.test_reset(); lib.mixer_init(44100); lib.mixer_set_limiter(0); lib.test_sink_clear()
    lib.mixer_set_sink(C.c_void_p(lib.test_sink_ptr())); C.c_int.in_dll(lib, 'stream_on').value = 0
    lib.mixer_set_output(8, 2, None); lib.mixer_route_bus_mask(2, 0x0101)            # like the test Pi: jack + HDMI plug, song on both
    def sink(o, nf): return bytes(C.string_at(C.addressof(C.c_int16.in_dll(lib, 'sink_buf')) + o * 44100 * 8 * 2, nf * 2 * lib.mixer_output_nch(o)))
    lib.mixer_add_aux_bus(C.c_void_p(lib.test_aux_d_ptr()), 1, 2)                    # a stereo song source on bus 2 (left twice the right)
    def both(p):
        lib.mixer_set_bus_pan(2, p); render(lib, 441); lib.test_sink_clear(); o0 = render(lib, 2205); s8 = sink(8, 2205)
        return [round(rms(o0, 2, 0)), round(rms(o0, 2, 1)), round(rms(s8, 2, 0)), round(rms(s8, 2, 1))]
    for name, duck in (('not ducked', 255), ('ducked', 100)):
        lib.mixer_duck(duck, 0); render(lib, 4410)
        c = both(128); l = both(0); r = both(255); hl = both(64); hr = both(192)
        check(f'song bus ({name}): centre is on both outputs, L = 2 R', c[0] > 200 and c[1] > 100 and c[2] == c[0] and c[3] == c[1] and abs(c[0] - 2 * c[1]) <= 4, c)
        check(f'song bus ({name}): BUSPAN 2,0 right silent on the jack and the HDMI, left unchanged', l[1] == 0 and l[3] == 0 and l[0] == c[0] and l[2] == c[0], l)
        check(f'song bus ({name}): BUSPAN 2,255 left silent, right unchanged', r[0] == 0 and r[2] == 0 and r[1] == c[1] and r[3] == c[1], r)
        check(f'song bus ({name}): BUSPAN 2,64 right at half, 2,192 left at half', hl[0] == c[0] and abs(hl[1] - c[1] / 2) <= 2 and hr[1] == c[1]
              and abs(hr[0] - c[0] * 127 / 256) <= c[0] * 0.02, (hl, hr))
        lib.mixer_set_bus_pan(0, 0); a = both(0); lib.mixer_set_bus_pan(0, 128)
        check(f'song bus ({name}): BUSPAN 0,0 (every bus) also pans the song', a[1] == 0 and a[0] > 200, a)
    lib.mixer_duck(255, 0); lib.mixer_set_bus_pan(0, 128); lib.mixer_set_output(8, 0, None)

def say_tests(lib):
    """1.4 SAY (CAPS2 2000): sfx holds count as playing for WAIT SFX, stop-all drops them; replacing an sfx stops its voices"""
    lib.test_reset(); lib.mixer_init(44100); lib.mixer_set_limiter(0)
    lib.mixer_stop_gen.restype = C.c_uint32
    stream_on = C.c_int.in_dll(lib, 'stream_on'); stream_on.value = 0
    def busy(s): lp = C.c_uint(); n = lib.mixer_sfx_busy(s, C.byref(lp)); return n, lp.value
    load_sfx(lib, 255, sfx_data(1, 3000, False), 3000); load_sfx(lib, 3, sfx_data(2, 3000, False), 3000)
    g = lib.mixer_stop_gen(); lib.mixer_sfx_hold(255, 1, C.c_uint32(g)); lib.mixer_sfx_hold(255, 1, C.c_uint32(g))
    check('two holds on sfx 255: busy 2 (any: 2), nothing playing', busy(255) == (2, 0) and busy(-1) == (2, 0) and lib.mixer_sfx_playing(255) == 0)
    lib.mixer_play_sfx(-1, 255, 200, 0); lib.mixer_sfx_hold(255, -1, C.c_uint32(g))
    check('started + one hold dropped: still busy 2, one voice', busy(255) == (2, 0) and lib.mixer_sfx_playing(255) == 1)
    lib.mixer_stop_all(); g2 = lib.mixer_stop_gen()
    check('stop all: holds gone, new stop generation', busy(-1) == (0, 0) and g2 != g)
    lib.mixer_sfx_hold(255, -1, C.c_uint32(g)); lib.mixer_sfx_hold(255, 1, C.c_uint32(g))
    check('a hold of an old generation is ignored', busy(255) == (0, 0))
    lib.mixer_play_sfx(-1, 255, 200, 0); lib.mixer_play_sfx(-1, 3, 200, 0)
    load_sfx(lib, 255, sfx_data(1, 4000, False), 4000)
    check('replacing sfx 255 stops only its voices (never plays freed data)', lib.mixer_sfx_playing(255) == 0 and lib.mixer_sfx_playing(3) == 1)
    render(lib, 441); lib.mixer_stop_all()

def tone_tests(lib):
    lib.test_reset()
    lib.mixer_init(44100)
    C.c_int.in_dll(lib, 'stream_on').value=0
    def send(*values):
        return lib.mixer_sound(bytes(values),len(values))
    def stereo(n):
        samples=memoryview(render(lib,n)).cast('h')
        return samples[::2].tolist(), samples[1::2].tolist()
    for pitch in (1,89,200,255):
        assert send(pitch,15,255,128,1)==0
        left,right=stereo(44099)
        freq=sum(a<=0<b for a,b in zip(left,left[1:]))
        check('SOUND pitch '+str(pitch), left==right and abs(freq-894886.25/(99+20*(256-pitch)))<1.5, freq)
        assert lib.mixer_sfx_busy(-1,None)==1
        render(lib,1)
        assert lib.mixer_sfx_busy(-1,None)==0 and not any(render(lib,128))
    assert send(1,1,255,0,1)==send(2,1,255,255,1)==0
    a,b=stereo(2940)
    c,d=stereo(2940)
    check('SOUND consecutive notes and hard pans',any(a) and not any(b) and not any(c) and any(d))
    assert send(1,20,255,0,1)==send(2,20,255,255,2)==0
    a,b=stereo(500)
    assert any(a) and any(b)
    assert send(1)==0
    a,b=stereo(500)
    check('SOUND stop one part',not any(a) and any(b))
    assert send(0)==0 and not any(render(lib,100))
    for bad in [(),(9,),(0,1,2,3,1),(1,0,2,3,1),(1,1,2,3,0),(1,1,2,3,9),(1,1)]:
        assert send(*bad)==2
    for i in range(1,9):
        for _ in range(256): assert send(89,1,100,128,i)==0
        assert send(1,1,255,128,i)==4
    check('SOUND eight bounded queues',lib.mixer_sfx_busy(-1,None)==8)
    lib.mixer_stop_all()
    assert not any(render(lib,500))
    lib.mixer_init(44101)
    for _ in range(15): assert send(1,1,0,128,1)==0
    assert not any(render(lib,44100)) and lib.mixer_sfx_busy(-1,None)==1
    render(lib,1)
    check('SOUND fractional timing and silence',not lib.mixer_sfx_busy(-1,None))

if __name__ == '__main__':
    tone_tests(build(os.path.join(ROOT, 'src/mixer.c'), 'tones'))
    ref = sys.argv[sys.argv.index('--ref') + 1] if '--ref' in sys.argv else '954fc20'
    identity_test(ref)
    unit_tests(build(os.path.join(ROOT, 'src/mixer.c'), 'unit'))
    place_tests(build(os.path.join(ROOT, 'src/mixer.c'), 'place'))
    mc_tests(build(os.path.join(ROOT, 'src/mixer.c'), 'mc'))
    sound_tests(build(os.path.join(ROOT, 'src/mixer.c'), 'sound'))
    song_bus_tests(build(os.path.join(ROOT, 'src/mixer.c'), 'song'))
    say_tests(build(os.path.join(ROOT, 'src/mixer.c'), 'say'))
    print('ALL PASS' if not FAILS else f'{len(FAILS)} FAILED: {FAILS}')
    sys.exit(1 if FAILS else 0)
