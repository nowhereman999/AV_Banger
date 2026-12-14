#!/usr/bin/env python3
"""GPL-2.0-or-later. Describe a local raw image for Raspberry Pi Imager 2.x."""
import argparse,hashlib,json
from pathlib import Path

def manifest(image, release_date, url=None):
    image=image.resolve()
    if image.suffix!='.img' or not image.is_file():raise ValueError('Expected an existing raw .img file')
    with image.open('rb') as f:digest=hashlib.file_digest(f,'sha256').hexdigest()
    return {'os_list':[{
        'name':'AV_Banger (Pi 3 / 4 / 5 test candidate)',
        'description':'Minimal CoCo HDMI/audio appliance. Configure account, keyboard, Wi-Fi and SSH in Imager. Pi 3 tested; Pi 4/5 qualification pending.',
        'icon':'','url':url or image.as_uri(),
        'extract_size':image.stat().st_size,'extract_sha256':digest,
        'image_download_size':image.stat().st_size,'image_download_sha256':digest,
        'release_date':release_date,'init_format':'systemd','architecture':'armv8',
        'devices':['pi3-64bit','pi4-64bit','pi5-64bit'],'capabilities':[],
    }]}
if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('image',type=Path);p.add_argument('output',type=Path)
    p.add_argument('--release-date',required=True);p.add_argument('--url')
    a=p.parse_args();a.output.write_text(json.dumps(manifest(a.image,a.release_date,a.url),indent=2)+'\n')
