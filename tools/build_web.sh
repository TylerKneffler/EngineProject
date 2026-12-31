#!/usr/bin/env bash
# Builds a project's game for the browser: Game.js, Game.wasm and WebGPUShaders/. The editor
# runs it in WSL2 (`engine export game --target Web`) and puts the page and the game's files
# around it (tools/pack_web.py); on a Linux computer it runs by hand:
#
#   tools/build_web.sh --project ../MyGame --out ../MyGame/build/Web [-- -DENGINE_...=ON ...]
#   tools/build_web.sh --check            says what is missing, exit code 0 when nothing is
#   tools/build_web.sh --setup            installs what is missing (compilers as root or with sudo)
#
# --project  the project's folder; without it the engine's own sandbox game
# --engine   the engine (default: the one this script is in)
# --out      gets Game.js, Game.wasm and WebGPUShaders/
# --config   Release (default) or RelWithDebInfo (functions keep their names)
#
# Emscripten: the version below, in ~/.cache/engine-builds; EMSDK names another one.
set -euo pipefail
version=7.0.5

emsdk() { local one; for one in "${EMSDK:-}" "$cache/emsdk" "$HOME/emsdk"; do [ -n "$one" ] && [ -f "$one/upstream/emscripten/emcc.py" ] && { echo "$one"; return; }; done; }
missing() {
  local one
  for one in ninja cmake git rsync python3; do command -v "$one" > /dev/null || echo "$one"; done
  [ -n "$(emsdk)" ] || echo Emscripten
}
setup() {
  if [ "$(missing)" != Emscripten ] && [ -n "$(missing)" ]; then setup_compilers; fi
  [ -z "$(emsdk)" ] || return 0
  mkdir -p "$cache"
  [ -d "$cache/emsdk" ] || git clone --depth 1 --branch "$version" https://github.com/emscripten-core/emsdk.git "$cache/emsdk"
  "$cache/emsdk/emsdk" install "$version" && "$cache/emsdk/emsdk" activate "$version"
}

. "$(dirname "${BASH_SOURCE[0]}")/build_common.sh"
read_options "$@"
prepare_sources
. "$(emsdk)/emsdk_env.sh" > /dev/null 2>&1
build="$work/build-web-$config"
names=; [ "$config" = Release ] || names=--profiling-funcs
compile "$build" emcmake cmake -DENGINE_PORTABLE_EXPORT=ON -DCMAKE_EXE_LINKER_FLAGS="$names"
if [ -n "$out" ]; then
  rm -rf "$out/WebGPUShaders"
  cp "$build/$config/$target.js" "$build/$config/$target.wasm" "$out/"
  cp -r "$build/WebGPUShaders" "$out/WebGPUShaders"
  echo "Built $out/$target.js"
fi
