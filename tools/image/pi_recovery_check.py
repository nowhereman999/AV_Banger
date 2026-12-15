"""Run on a test Pi as an ordinary user. Never write to live AV_Banger paths."""
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import runpy
import shutil
import struct
import subprocess as sp
import tempfile
import uuid
import make_update


def exercise(tmp):
    root = tmp/'root'
    data = root/'sbdata'
    trust = root/'etc/avb-update'
    app = root/'opt/avbanger'
    for d in (data, trust, app):
        d.mkdir(parents=True)
    old = Path('/opt/avbanger/avbvideo')
    video = app/'avbvideo'
    shutil.copy2(old, video)
    pub = trust/'update-signing.pub'
    counter = trust/'sequence'
    counter.write_text('1')
    key = tmp/'key'
    sp.run(['openssl','genpkey','-algorithm','ED25519','-out',key],check=True)
    sp.run(['openssl','pkey','-in',key,'-pubout','-out',pub],check=True)
    rec = runpy.run_path('/usr/local/libexec/avb-recover')
    package = data/'avbanger-update.avb'
    pending = root/rec['BACKUP']/'pending'
    result = data/'UPDATE_RESULT.txt'
    # Distinguish the candidate from the original without changing executable code.
    candidate = tmp/'candidate'
    candidate.write_bytes(old.read_bytes()+b'AVB DISPOSABLE TEST')
    def build(n):
        make_update.build_update(out=package,version='probe',revision='isolated',
            signing_key=key,public=pub,sequence=n,avbvideo=candidate,
            include_helpers=False,include_docs=False)
        return package.read_bytes()

    def install():
        return sp.run(['/usr/local/sbin/avb-update','--root',root,'--sbdata',data,'--boot'],
                      capture_output=True,text=True,timeout=30)

    def reject(label, blob):
        package.write_bytes(blob)
        r = install()
        assert r.returncode and 'Verification failed' in r.stderr, (r.stdout,r.stderr)
        assert not pending.exists() and video.read_bytes()==old.read_bytes()
        print('PASS reject',label)

    signed = build(2)
    test_pub = pub.read_bytes()
    shutil.copyfile('/etc/avb-update/update-signing.pub',pub)
    reject('foreign key with installed trust anchor',signed)
    pub.write_bytes(test_pub)
    reject('unsigned',b'unsigned')
    reject('modified payload',signed[:-1]+bytes([signed[-1]^1]))
    assert counter.read_text().strip()=='1'
    package.write_bytes(signed)
    r = install()
    assert r.returncode==0 and pending.exists(), (r.stdout,r.stderr)
    assert video.read_bytes()==candidate.read_bytes()
    rec['boot'](root,lambda: (_ for _ in ()).throw(AssertionError('unexpected install')))
    assert not pending.exists() and result.read_text().startswith('ROLLED BACK')
    reject('replay after interrupted update',signed)
    assert counter.read_text().strip()=='2'

    bus = '/avb-qa-'+uuid.uuid4().hex[:16]
    env = dict(os.environ, AVB_SFX_DIR=str(data), AVB_PAIR_FAKE='1', AVB_JOY='off',
               AVB_HID='off', COCOMIXER_TEST_PACE='1', SDL_VIDEODRIVER='dummy',
               AVB_TEST_RELEASE_FILE=str(root/'usr/share/avbanger/RELEASE_VERSION.md'))
    children = []
    def control(action):
        if action=='start':
            with open(tmp/'process.log','a') as log:
                for args in (['/opt/avbanger/avbangerd','-n','-s',str(tmp/'test.sock'),
                              '-D','null','-M','off','-B',str(data),'-X','1','-R','0','-v',bus],
                             [video,'--shm',bus,'--headless',tmp,'--ticks','9000','--bank',data]):
                    children.append(sp.Popen(args,env=env,stdout=log,stderr=log))
        elif action=='stop':
            while children:
                p=children.pop()
                if p.poll() is None:
                    p.terminate()
                try:
                    p.wait(timeout=5)
                except sp.TimeoutExpired:
                    p.kill()
                    p.wait()
        else:
            assert action=='reset-failed'
    def probe():
        if len(children)!=2 or any(p.poll() is not None for p in children):
            return None
        with open('/dev/shm'+bus,'rb') as f:
            header=f.read(32)
        if len(header)==32 and header[:4]==b'AVB1':
            return [p.pid for p in children],struct.unpack_from('<II',header,24)
    def healthy():
        return rec['healthy'](probe,attempts=12)
    try:
        for sequence in (3,4):
            build(sequence)
            r=install()
            assert r.returncode==0 and pending.exists(), (r.stdout,r.stderr)
            control('start')
            assert healthy(), 'candidate failed to start'
            if sequence==3:
                children[1].terminate()
                children[1].wait(timeout=5)
            rec['confirm'](root,healthy,control)
            assert not pending.exists() and counter.read_text().strip()==str(sequence)
            if sequence==3:
                assert result.read_text().startswith('ROLLED BACK')
                assert video.read_bytes()==old.read_bytes() and healthy()
                print('PASS terminated test renderer, restored original and resumed heartbeats')
            else:
                assert result.read_text().startswith('SUCCESS')
                assert video.read_bytes()==candidate.read_bytes()
                print('PASS confirmed healthy update')
            control('stop')
    except Exception:
        print((tmp/'process.log').read_text()[-900:])
        raise
    finally:
        control('stop')


if __name__=='__main__':
    if os.geteuid()==0 or not __debug__:
        raise SystemExit('Use a non-root account and enable assertions')
    with tempfile.TemporaryDirectory() as tmp:
        exercise(Path(tmp))
