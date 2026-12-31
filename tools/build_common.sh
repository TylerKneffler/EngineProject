# What build_linux.sh and build_web.sh share: their options, and the copy of the sources that
# they compile. Included by them, after they have defined missing, setup and pack.

project=; engine="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"; out=; target=Game; config=Release; options=()
cache="${XDG_CACHE_HOME:-$HOME/.cache}/engine-builds"

# The command line. Sets the variables above; --check, --setup and --pack are done here.
read_options() {
  local self="tools/$(basename "$0")" lacks
  while [ $# -gt 0 ]; do
    case $1 in
      --check) lacks=$(missing); [ -z "$lacks" ] && { echo "Everything is there."; exit 0; }; echo "Missing: $(echo "$lacks" | tr '\n' ' ')"; exit 1 ;;
      --setup) setup; exit ;;
      --pack) shift; pack "$@"; exit ;;
      --project) project=$(cd "$2" && pwd); shift 2 ;;
      --engine) engine=$(cd "$2" && pwd); shift 2 ;;
      --out) mkdir -p "$2"; out=$(cd "$2" && pwd); shift 2 ;;
      --target) target=$2; shift 2 ;;
      --config) config=$2; shift 2 ;;
      --) shift; options=("$@"); break ;;
      *) echo "Unknown option $1" >&2; exit 2 ;;
    esac
  done
  lacks=$(missing); [ -z "$lacks" ] || { echo "Missing on this Linux: $(echo "$lacks" | tr '\n' ' ')- run $self --setup" >&2; exit 3; }
}

# The compilers and libraries of both; as root, or with sudo. Prints what to do on a Linux it does not know.
setup_compilers() {
  local as=(); [ "$(id -u)" = 0 ] || as=(sudo)
  if command -v apt-get > /dev/null; then
    "${as[@]}" apt-get update
    "${as[@]}" env DEBIAN_FRONTEND=noninteractive apt-get install -y clang lld ninja-build cmake git rsync pkg-config ccache \
      libx11-dev libxext-dev libxcursor-dev libxi-dev libxrandr-dev libxss-dev libxtst-dev libxfixes-dev libwayland-dev wayland-protocols \
      libxkbcommon-dev libegl-dev libdecor-0-dev libdbus-1-dev libudev-dev libasound2-dev libpulse-dev libvulkan1 mesa-vulkan-drivers
  elif command -v pacman > /dev/null; then
    "${as[@]}" pacman -Sy --needed --noconfirm clang lld ninja cmake git rsync pkgconf ccache libx11 libxext libxcursor libxi libxrandr \
      libxss libxtst libxfixes wayland wayland-protocols libxkbcommon mesa libdecor dbus systemd-libs alsa-lib libpulse vulkan-icd-loader
  elif command -v dnf > /dev/null; then
    "${as[@]}" dnf install -y clang lld ninja-build cmake git rsync pkgconf ccache libX11-devel libXext-devel libXcursor-devel libXi-devel \
      libXrandr-devel libXScrnSaver-devel libXtst-devel libXfixes-devel wayland-devel wayland-protocols-devel libxkbcommon-devel \
      mesa-libEGL-devel libdecor-devel dbus-devel systemd-devel alsa-lib-devel pulseaudio-libs-devel vulkan-loader mesa-vulkan-drivers
  else
    echo "No package manager this script knows. Install: $(missing | tr '\n' ' ')" >&2; return 1
  fi
}

on_windows() { [ "$(stat -f -c %T "$1")" = v9fs ] || [ "$(stat -f -c %T "$1")" = 9p ] || [[ $1 == /mnt/[a-z]/* ]]; }

# What the build reads; assets stay where they are.
copy_sources() {
  mkdir -p "$2"
  rsync -a --delete --prune-empty-dirs --exclude .git --exclude .local --exclude /build --exclude /Export --exclude '*.proj' \
    --include '*/' --include '*.cpp' --include '*.c' --include '*.h' --include '*.hpp' --include '*.inl' --include '*.hlsl' --include '*.hlsli' \
    --include '*.cmake' --include 'CMakeLists.txt' --include 'CMakePresets.json' --include 'overrides.json' --include '*.py' --include '*.in' \
    --exclude '*' "$1/" "$2/"
}

# Sets work (this project's folder in the cache) and source (what CMake reads). Sources on a
# Windows drive are first copied into Linux' own file system: compiling across the border
# takes many times longer.
prepare_sources() {
  local where="${project:-$engine}" file new copy
  work="$cache/$(basename "$where")-$(echo "$where" | cksum | cut -d' ' -f1)"
  mkdir -p "$work" "$cache/libraries"
  if on_windows "$engine"; then echo "Copying the engine's sources..."; copy_sources "$engine" "$work/engine"; engine="$work/engine"; fi
  source=$engine
  [ -n "$project" ] || return 0
  if on_windows "$project"; then
    echo "Copying the project's sources..."
    copy_sources "$project" "$work/project"
    # The copy names the copied engine; only written when it changes, or CMake starts over.
    for file in "$project"/*.proj; do
      new=$(sed "s|<EngineDirectory>[^<]*</EngineDirectory>|<EngineDirectory>$engine</EngineDirectory>|" "$file")
      copy="$work/project/$(basename "$file")"
      [ -f "$copy" ] && [ "$(cat "$copy")" = "$new" ] || printf '%s\n' "$new" > "$copy"
    done
    project="$work/project"
  fi
  source=$project
}

# compile <build folder> <cmake command...>: configures and builds.
compile() {
  local build=$1 launcher=(); shift
  command -v ccache > /dev/null && launcher=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
  echo "Configuring $source"
  "$@" -S "$source" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE="$config" -DENGINE_LIBRARIES_OVERRIDE="$cache/libraries" "${launcher[@]}" "${options[@]}"
  echo "Building $target"
  cmake --build "$build" --target "$target"
}
