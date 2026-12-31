#!/usr/bin/env bash
# Builds a project's game for Linux. The editor runs it in WSL2 (Preferences >
# Build Targets, `engine export game --target Linux`); on a Linux computer it
# runs by hand:
#
#   tools/build_linux.sh --project ../MyGame --out ../MyGame/build/Linux [-- -DENGINE_...=ON ...]
#   tools/build_linux.sh --check            says what is missing, exit code 0 when nothing is
#   tools/build_linux.sh --setup            installs what is missing (root or sudo)
#   tools/build_linux.sh --pack <folder> <program in it> <file.tar.gz>
#
# --project  the project's folder; without it the engine's own sandbox game
# --engine   the engine (default: the one this script is in)
# --out      gets the program (Game) and VulkanShaders/, WebGPUShaders/
# --target   what to build (default Game)
# --config   Release (default) or RelWithDebInfo
#
# Compilers' output and downloaded libraries stay in ~/.cache/engine-builds.
set -euo pipefail

missing() {
  local one
  for one in clang clang++ ld.lld ninja cmake git rsync pkg-config; do command -v "$one" > /dev/null || echo "$one"; done
  for one in X11/Xlib.h X11/extensions/Xrandr.h X11/extensions/XInput2.h X11/Xcursor/Xcursor.h xkbcommon/xkbcommon.h wayland-client.h; do
    [ -e "/usr/include/$one" ] || echo "$one"; done
}
setup() { setup_compilers; }

# Files a Windows drive hands out are all marked executable; in the archive only the game is.
pack() {
  local folder=$1 program=$2 archive=$3 whole
  whole="${archive%.gz}"; rm -f "$whole" "$archive"
  local name; name=$(basename "$folder"); cd "$folder/.."
  find "$name" -type f ! -path "$name/$program" -print0 |
    tar --null -T - --owner=0 --group=0 --mode=644 --transform "s,^$name,${program}," -cf "$whole"
  tar --owner=0 --group=0 --mode=755 --transform "s,^$name,${program}," -rf "$whole" "$name/$program"
  gzip -f "$whole"; echo "Packed $archive"
}

. "$(dirname "${BASH_SOURCE[0]}")/build_common.sh"
read_options "$@"
prepare_sources
build="$work/build-$config"
compile "$build" cmake -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_EXE_LINKER_FLAGS="-fuse-ld=lld -static-libstdc++ -static-libgcc"
if [ -n "$out" ]; then
  rm -rf "$out/VulkanShaders" "$out/WebGPUShaders"
  strip -o "$work/$target.stripped" "$build/$config/$target"
  cp "$work/$target.stripped" "$out/$target"
  for shaders in VulkanShaders WebGPUShaders; do [ -d "$build/$shaders" ] && cp -r "$build/$shaders" "$out/$shaders"; done
  echo "Built $out/$target (with symbols: $build/$config/$target)"
fi
