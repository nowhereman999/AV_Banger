#!/usr/bin/env python3
"""Identify disposable build packages; preserve versioned runtime libraries."""
import re, sys

def is_build_package(name):
 name=name.split(':',1)[0]
 if name in {'build-essential','make','dpkg-dev','cmake','cmake-data','pkg-config','pkgconf','pkgconf-bin','gdb'}:
  return True
 if name.endswith('-dev') or name.startswith(('linux-headers-','linux-kbuild-')):
  return True
 if name.endswith('-base'):
  return False
 return bool(re.fullmatch(r'(?:gcc|g\+\+|cpp|binutils)(?:-[a-z0-9]+)*',name))

if __name__=='__main__':
 for line in sys.stdin:
  fields=line.split()
  if len(fields)==2 and fields[0]=='ii' and is_build_package(fields[1]):
   print(fields[1])
