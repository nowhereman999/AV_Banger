"""Reproduce one V1.0 source archive without extracting or running upstream code."""
import concurrent.futures,hashlib,pathlib,sys,tarfile,subprocess,urllib.parse,time
from pathlib import Path
i=sys.argv[1]
assert i in [f'{n:02}' for n in range(1,7)]
out=Path('AV_Banger-1.0-OS-source-'+i+'.tar')
checks={l.split()[1]:l.split()[0] for l in Path('frozen-assets.sha256').read_text().splitlines()}
def sha(p):
 with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
def download(row):
 _,name,size,digest,url=row
 p=Path('incoming')/name
 assert p.name==name and not p.is_symlink()
 u=urllib.parse.urlsplit(url)
 assert u.scheme=='https' and u.netloc in ('deb.debian.org','archive.raspberrypi.com')
 urls=[url,url.replace('+','%2B'),url.replace('archive.raspberrypi.com','archive.raspberrypi.org').replace('+','%2B')]
 for source in urls:
  if p.exists() and p.stat().st_size==int(size) and sha(p)==digest:return p
  subprocess.run(['curl','-q','-fsSL','--proto','=https','--retry','2','--max-time','240','-o',str(p),source])
 if p.exists() and p.stat().st_size==int(size) and sha(p)==digest:return p
 raise RuntimeError(name)
rows=[l.split('\t') for l in Path('docs/OS_SOURCES.tsv').read_text().splitlines() if l.startswith(i+'\t')]
Path('incoming').mkdir(exist_ok=True)
with concurrent.futures.ThreadPoolExecutor(5) as pool,tarfile.open(out,'w') as t:
 for p in pool.map(download,rows):
  entry=tarfile.TarInfo('sources/'+p.name);entry.size=p.stat().st_size
  with p.open('rb') as src:t.addfile(entry,src)
assert sha(out)==checks[out.name]
print(out,sha(out))
