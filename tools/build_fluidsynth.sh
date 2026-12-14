#!/bin/sh
# Isolated dependency build: no sudo, system installs, or service changes.
set -eu
script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
deps_dir=${DEPS_DIR:-"$script_dir/../deps"}
jobs=${JOBS:-2}
case "$jobs" in ''|*[!0-9]*|0) echo "JOBS must be a positive integer" >&2; exit 2;; esac
mkdir -p "$deps_dir"
deps_dir=$(CDPATH= cd -- "$deps_dir" && pwd)
prefix=${FLUID_PREFIX:-"$deps_dir/fluidsynth"}
mkdir -p "$prefix"
prefix=$(CDPATH= cd -- "$prefix" && pwd)
version=2.6.2
expected=ca376b42a3c1b186a4c8c248931789a455ac94a89b777394969d678010c2f91f
archive="$deps_dir/src/fluidsynth-$version.tar.gz"
source_dir="$deps_dir/src/fluidsynth-$version"
build_dir="$deps_dir/build/fluidsynth-$version"
mkdir -p "$deps_dir/src" "$build_dir"
for tool in cmake curl tar python3; do
    command -v "$tool" >/dev/null 2>&1 || { echo "Missing build tool: $tool" >&2; exit 1; }
done
if [ ! -f "$archive" ]; then
    temporary="$archive.download.$$"
    trap 'rm -f "$temporary"' EXIT HUP INT TERM
    curl -fL --retry 2 --connect-timeout 20 \
        "https://github.com/FluidSynth/fluidsynth/archive/refs/tags/v$version.tar.gz" \
        -o "$temporary"
    mv "$temporary" "$archive"
    trap - EXIT HUP INT TERM
fi
# Never extract/build an archive whose expected bytes have not been verified.
python3 - "$archive" "$expected" <<'PY'
import hashlib, pathlib, sys
archive, expected = pathlib.Path(sys.argv[1]), sys.argv[2]
actual = hashlib.sha256(archive.read_bytes()).hexdigest()
if actual != expected:
    raise SystemExit(f'Archive checksum mismatch: {actual}; expected {expected}. '
                     f'Remove {archive} only after investigating, then retry.')
print(f'Verified FluidSynth source SHA-256: {actual}')
PY
if [ ! -d "$source_dir" ]; then tar -xzf "$archive" -C "$deps_dir/src"; fi
case "$(uname -s)" in
    Linux) alsa=ON; coreaudio=OFF;;
    Darwin) alsa=OFF; coreaudio=ON;;
    *) echo "This build script supports Linux and macOS." >&2; exit 1;;
esac
cmake -S "$source_dir" -B "$build_dir" \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" \
    -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_INSTALL_RPATH="$prefix/lib" \
    -DBUILD_SHARED_LIBS=ON -Denable-native-dls=ON -Dosal=cpp11 \
    -Denable-alsa="$alsa" -Denable-coreaudio="$coreaudio" \
    -Denable-pulseaudio=OFF -Denable-pipewire=OFF -Denable-jack=OFF \
    -Denable-dbus=OFF -Denable-ladspa=OFF -Denable-readline=OFF \
    -Denable-sdl3=OFF -Denable-network=OFF -Denable-libsndfile=ON
cmake --build "$build_dir" -j "$jobs"
cmake --install "$build_dir"
"$prefix/bin/fluidsynth" --version
printf '\nDependency installed in %s\nBuild player with: make FLUID_PREFIX="%s"\n' "$prefix" "$prefix"
