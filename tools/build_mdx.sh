#!/bin/bash
# Builds a private static library for Sharp X68000 MDX (+PDX) on the chip music bus:
#   deps/mdxmini   mdxmini 2.0.0 (github.com/mistydemeo/mdxmini, GPL-2.0-or-later)
# Exclude mdxmini's bundled YM2151 source and header.
# AV_Banger supplies a separate ymfm adapter at link time.
# Usage: tools/build_mdx.sh         Env: CC (default gcc)
# Needs: git gcc ar. No system install, no sudo.
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT=$PWD
CC=${CC:-gcc}
MDX_TAG=v2.0.0
SRC=$ROOT/deps/src
mkdir -p "$SRC"
cd "$SRC"
if [ ! -d mdxmini-${MDX_TAG#v} ]; then
    git -c advice.detachedHead=false clone -q --depth 1 -b $MDX_TAG https://github.com/mistydemeo/mdxmini.git mdxmini-${MDX_TAG#v}
fi

P=$ROOT/deps/mdxmini; B=$ROOT/deps/build/mdxmini; rm -rf "$B" "$P"; mkdir -p "$B/src" "$P/lib" "$P/include/mdxmini" "$P/share/doc"
# private copy of the sources with the YM2151 core swapped out
cp "$SRC/mdxmini-${MDX_TAG#v}/src/"*.[ch] "$B/src/"
rm -f "$B/src/ym2151.c"
cp "$ROOT/src/mdx/ym2151.h" "$B/src/ym2151.h"
cd "$B/src"
for f in mdxmini mdx2151 mdxmml_ym2151 pdxfile mdxfile pcm8 nlg; do
    $CC -O2 -fPIC -w -DUSE_NLG -I. -c $f.c -o "$B/$f.o"
done
ar rcs "$P/lib/libmdxmini.a" "$B"/*.o
cp mdxmini.h mdx.h pcm8.h class.h ym2151.h "$P/include/mdxmini/"
cp "$SRC/mdxmini-${MDX_TAG#v}/COPYING" "$SRC/mdxmini-${MDX_TAG#v}/AUTHORS" "$P/share/doc/"
echo "mdxmini (YM2151 via ymfm) in $P"
