"""GPL-2.0-or-later. Exercise image authentication and media boundaries."""
import subprocess
import tempfile
import unittest
from pathlib import Path
import release_signature as signing


class Security(unittest.TestCase):
    def test_inventory(self):
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp)
            key, pub = d/'key', d/'pub'
            subprocess.run(['openssl','genpkey','-algorithm','ED25519','-out',key],check=True)
            subprocess.run(['openssl','pkey','-in',key,'-pubout','-out',pub],check=True)
            release = d/'release'
            release.mkdir()
            for name in ('test.img.xz','test.rpi-imager-manifest'):
                (release/name).write_bytes(b'original')
            signing.release(release,pub,key)
            signing.release(release,pub)
            for name in ('test.img.xz','test.rpi-imager-manifest','extra'):
                target = release/name
                target.write_bytes(b'modified')
                with self.assertRaises(ValueError):
                    signing.release(release,pub)
                target.write_bytes(b'original')
            (release/'extra').unlink()
            (release/'SHA256SUMS.txt.sig').write_bytes(bytes(64))
            with self.assertRaises(subprocess.CalledProcessError):
                signing.release(release,pub)

    def test_limits(self):
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp)
            (d/'data').write_bytes(b'1234')
            (d/'alias').symlink_to('data')
            source = """
#include "media_limits.h"
#include <assert.h>
int main(void) {
    assert(avb_regular_media("data",4));
    assert(!avb_regular_media("data",3));
    assert(!avb_regular_media("alias",4));
    assert(!avb_regular_media(".",4096));
    assert(avb_movie_dimensions(4096,2160));
    assert(avb_movie_dimensions(1081,1921));
    assert(!avb_movie_dimensions(4096,2161));
    assert(!avb_movie_dimensions(-1,1080));
    assert(!avb_movie_dimensions(2147483647,2147483647));
}
"""
            subprocess.run(['cc','-I',Path(__file__).resolve().parents[2]/'avbvideo',
                            '-x','c','-','-o',d/'test'],input=source,text=True,check=True)
            subprocess.run([d/'test'],cwd=d,check=True)


if __name__ == '__main__':
    unittest.main()
