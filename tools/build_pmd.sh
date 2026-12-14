#!/bin/bash
# Builds a private static library for the NEC PC-98 / PC-88 formats of the chip music bus:
#   deps/fmplayer  98fmplayer @4fa914e (github.com/myon98/98fmplayer, BSD-2-Clause): PMD (.M/.M2/.MZ)
#                  and FMP (.OPI/.OVI/.OZI) via its fmdriver + libopna (YM2608 OPNA emulation).
# No ROM is used or needed (the OPNA rhythm section stays silent).
# Usage: tools/build_pmd.sh         Env: CC (default gcc)
# Needs: git gcc ar. No system install, no sudo.
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT=$PWD
CC=${CC:-gcc}
FMP_COMMIT=4fa914e4b2b994cb3ccf92d571a20a7cdf1fe36a
SRC=$ROOT/deps/src
mkdir -p "$SRC"
cd "$SRC"
if [ ! -d 98fmplayer-${FMP_COMMIT:0:7} ]; then
    git clone -q https://github.com/myon98/98fmplayer.git 98fmplayer-${FMP_COMMIT:0:7}
    git -C 98fmplayer-${FMP_COMMIT:0:7} -c advice.detachedHead=false checkout -q $FMP_COMMIT
fi

# --- 98fmplayer fmdriver + libopna
P=$ROOT/deps/fmplayer; B=$ROOT/deps/build/fmplayer; rm -rf "$B"; mkdir -p "$B" "$P/lib" "$P/include" "$P/share/doc"
cd "$SRC/98fmplayer-${FMP_COMMIT:0:7}"
for f in libopna/opnaadpcm libopna/opnadrum libopna/opnafm libopna/opnassg-sinc-c libopna/opnassg libopna/opnatimer \
         libopna/opna fmdriver/fmdriver_pmd fmdriver/fmdriver_fmp fmdriver/fmdriver_common fmdriver/ppz8 \
         common/fmplayer_file common/fmplayer_file_unix; do
    $CC -std=c99 -D_POSIX_C_SOURCE=200809L -O2 -fPIC -w -I. -c $f.c -o "$B/$(basename $f).o"
done
rm -f "$P/lib/libfmplayer.a"; ar rcs "$P/lib/libfmplayer.a" "$B"/*.o
rm -rf "$P/include"/*; mkdir -p "$P/include/fmdriver" "$P/include/libopna" "$P/include/common" "$P/include/leveldata"
cp fmdriver/*.h "$P/include/fmdriver/"; cp libopna/*.h "$P/include/libopna/"; cp common/fmplayer_file.h "$P/include/common/"; cp leveldata/leveldata.h "$P/include/leveldata/"
cp LICENSE "$P/share/doc/"
echo "98fmplayer fmdriver + libopna in $ROOT/deps/fmplayer"
