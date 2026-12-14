"""Exercise the live producer and renderer in separate processes without opening audio or a window."""
import ctypes as C
import os
from pathlib import Path
import subprocess
import tempfile
import time
from PIL import Image

root = Path(__file__).resolve().parents[1]
subprocess.run(['make', 'avbvideo'], cwd=root, check=True)
name = f'/avbv-{os.getpid()}'.encode()
with tempfile.TemporaryDirectory() as tmp:
    base = Path(tmp)
    lib = base / 'link.so'
    subprocess.run(['cc', '-std=gnu11', '-shared', '-fPIC', 'src/video_link.c', '-o', lib],
                   cwd=root, check=True)
    link = C.CDLL(str(lib))
    assert link.avbv_start(name) == 0, 'could not create private shared-memory ring'
    dest = base / 'capture'
    art = base / '001'
    art.mkdir()
    # Two indexed pixels. Entry 1 is opaque; entry 0 shows the background.
    im = Image.new('P', (2,1))
    im.putpalette([0,0,0, 100,120,140]+[0,0,0]*254)
    im.putdata([0,1])
    im.save(art / 'indexed.png', transparency=0)
    (art / 'bank.txt').write_text('mode 2\nimage 0 indexed.png\n')
    def now():
        return int(time.clock_gettime(time.CLOCK_MONOTONIC)*1000) & 0xffffffff
    def query(op):
        reply = (C.c_ubyte*14)()
        n = link.avbv_query(now(), op, 0, reply)
        return bytes(reply[:n])
    def send(*command):
        buf = bytes(command[1:])
        link.avbv_send(now(), command[0], buf, len(buf))
    def wait(test):
        end = time.monotonic()+4
        while time.monotonic()<end:
            link.avbv_heartbeat(now())
            if test():
                return
            time.sleep(0.005)
        raise AssertionError(f'timed out, VIDEOINFO={query(14).hex()}')
    def run(reset):
        renderer = subprocess.Popen([root/'build/avbvideo', '--shm',name,'--bank',base,
                                     '--headless',dest,'--ticks','1200'])
        try:
            wait(lambda: query(14)[0]==3)  # missing startup bank; still accepts commands
            assert query(13)==b'\0\1'
            send(0x40,0x78,1)
            wait(lambda: query(13)==b'\0\3' and query(14)[11:13]==bytes([1,0]))
            send(0x40,0x78,2)
            wait(lambda: query(14)[11:13]==bytes([1,2]))
            e = (C.c_ubyte*4)()
            assert link.avbv_event(e) and bytes(e)==bytes([8,6,2,0])
            send(0x40,3,1,150,180,230)
            if reset:
                send(0x40,0)
            send(0x40,2,63)
            send(0x40,9,0)
            # VSYNC is generated at end of tick after all prior commands have been applied.
            send(0x40,0x72,1)
            wait(lambda: link.avbv_event(e) and e[0]==12)
        finally:
            renderer.terminate()
            renderer.wait(timeout=5)
        assert renderer.returncode==0 and query(13)==b'\0\1'
        with Image.open(dest/'last.png') as frame:
            rgb = frame.convert('RGB')
            assert rgb.getpixel((60,90))==(255,255,255)
            assert rgb.getpixel((250,90))==((100,120,140) if reset else (150,180,230))
    run(False)
    # Drain any vsync report posted between the last poll and clean shutdown.
    event = (C.c_ubyte*4)()
    while link.avbv_event(event):
        pass
    run(True)
    while link.avbv_event(event):
        pass
    # systemd-logind RemoveIPC: the name vanishes while the daemon keeps running, then the
    # renderer (re)starts. It must attach once the daemon re-publishes the ring.
    libc = C.CDLL(None, use_errno=True)
    assert libc.shm_unlink(name) == 0
    renderer = subprocess.Popen([root/'build/avbvideo', '--shm',name,'--bank',base,
                                 '--headless',dest,'--ticks','100000'])
    try:
        time.sleep(1.0)
        link.avbv_heartbeat(now())
        assert query(13)==b'\0\1', 'renderer attached to a removed ring?'
        def maintained():
            nonlocal_flag[0] |= link.avbv_maintain(now()) == 1
            return nonlocal_flag[0] and query(14)[0] in (2,3)
        nonlocal_flag = [False]
        wait(maintained)
        send(0x40,0x78,1)
        wait(lambda: query(13)==b'\0\3')
    finally:
        renderer.terminate()
        renderer.wait(timeout=5)

    # Sprite sheet in a private bank: SPRDEF+SPRPOS must appear on the captured frame.
    art_s = base / '002'
    art_s.mkdir()
    from shutil import copy2
    src_bank = root/'testassets/video/001'
    copy2(src_bank/'hero.png', art_s/'hero.png')
    (art_s/'bank.txt').write_text('mode 2\nsheet 0 hero.png 16x16\nfont 0 builtin\n')
    dest_s = base / 'sprite-capture'
    dest_s.mkdir()
    renderer = subprocess.Popen([root/'build/avbvideo','--shm',name,'--bank',base,
                                 '--headless',dest_s,'--ticks','100000'])
    try:
        wait(lambda: query(14)[0] in (2,3))
        send(0x40,0x78,2)
        wait(lambda: query(13)==b'\0\3' and query(14)[11:13]==bytes([2,0]))
        send(0x40,1,2)          # MODE 2
        send(0x40,2,0)          # CLS 0
        send(0x40,0x10,0,0,0)   # SPRDEF 0 sheet 0 frame 0
        send(0x40,0x11,0,0,40,0,80)  # SPRPOS 0,40,80
        send(0x40,0x72,1)
        e = (C.c_ubyte*4)()
        wait(lambda: link.avbv_event(e) and e[0]==12)
    finally:
        renderer.terminate()
        renderer.wait(timeout=5)
    with Image.open(dest_s/'last.png') as frame:
        rgb = frame.convert('RGB')
        assert rgb.getpixel((44,80))==(200,16,16), rgb.getpixel((44,80))
        assert rgb.getpixel((0,0))==(0,0,0)

    # Tile map on the bus: bank 3 with tiles + map; MAP 0 sent while the bank loads still shows it,
    # then SCROLL 320,0 brings the lake on screen.
    art_m = base / '003'
    art_m.mkdir()
    for f in ('tiles.png', 'map.csv', 'hero.png', 'bank.txt'):
        copy2(root/'testassets/video/002'/f, art_m/f)
    dest_m = base / 'map-capture'
    dest_m.mkdir()
    renderer = subprocess.Popen([root/'build/avbvideo','--shm',name,'--bank',base,
                                 '--headless',dest_m,'--ticks','100000'])
    try:
        wait(lambda: query(14)[0] in (2,3))
        send(0x40,0x78,3)               # BANK 3:MODE 2:MAP 0 without waiting for the load (BASIC style)
        send(0x40,1,2)
        send(0x40,0x30,1,0)
        wait(lambda: query(13)==b'\0\3' and query(14)[11:13]==bytes([3,0]))
        send(0x40,0x33,1,1,0x40,0,0)    # SCROLL 320,0
        send(0x40,0x72,1)
        e = (C.c_ubyte*4)()
        wait(lambda: link.avbv_event(e) and e[0]==12)
    finally:
        renderer.terminate()
        renderer.wait(timeout=5)
    with Image.open(dest_m/'last.png') as frame:
        rgb = frame.convert('RGB')
        assert rgb.getpixel((130,50))==(30,90,200), rgb.getpixel((130,50))
        assert rgb.getpixel((100,50))==(34,139,34), rgb.getpixel((100,50))
print('PASS live bus, renderer restart, async bank switch and failure, indexed alpha/palette, reset, re-publish after RemoveIPC, sprite and scrolled tile map on the bus')
