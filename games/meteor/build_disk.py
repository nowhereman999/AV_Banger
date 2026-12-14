#!/usr/bin/env python3
"""Add METEOR without changing existing files. GPL-2.0-or-later."""
from pathlib import Path
import sys,hashlib
r=Path(__file__).resolve().parents[2];sys.path.insert(0,str(r/'coco'))
from build_keys import disk_binary
from mkbasdsk import read_dsk,dsk,basic_file
src=Path(sys.argv[1]);dst=Path(sys.argv[2]);files=read_dsk(src.read_bytes())
program=(Path(__file__).parent/'METEOR.BAS').read_text()
assert max(len(l) for l in program.splitlines())<249
entries=[(*n.rsplit('.',1),*v) for n,v in files.items() if n not in ('METEOR.BAS','METKEY.BIN')]
entries.append(('METKEY','BIN',2,0,disk_binary()))
entries.append(('METEOR','BAS',0,0,basic_file(program)))
blob=dsk(entries);again=read_dsk(blob)
for n,v in files.items():
 if n not in ('METEOR.BAS','METKEY.BIN'):assert again[n]==v,n
assert again['METEOR.BAS'][2]==basic_file(program)
dst.write_bytes(blob)
print('Preserved',list(files),'added METEOR',len(basic_file(program)),'bytes; SHA256',hashlib.sha256(blob).hexdigest())
