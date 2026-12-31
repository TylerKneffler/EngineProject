#!/usr/bin/env bash
# Builds a project's game for Android: lib/<processor>/libGame.so, java/ and VulkanShaders/. The
# editor runs it in WSL2 (`engine export game --target Android`) and has the app put together
# (tools/pack_android.py); on a Linux computer it runs by hand:
#
#   tools/build_android.sh --project ../MyGame --out ../MyGame/build/Android [-- -DENGINE_...=ON ...]
#   tools/build_android.sh --check            says what is missing, exit code 0 when nothing is
#   tools/build_android.sh --setup            installs what is missing (compilers as root or with sudo). It
#                                             downloads Google's Android SDK and NDK: using them means accepting
#                                             their licence, https://developer.android.com/studio/terms
#   tools/build_android.sh --setup-emulator   a phone in a window, for tests (needs /dev/kvm)
#   tools/build_android.sh --pack <arguments of pack_android.py>
#   tools/build_android.sh --run <app.apk> <app id> [NAME=value | --argument ...]
#                                             on the connected phone (adb), or in the emulator; a test build
#                                             takes the arguments, NAME=value as an environment variable
#
# --project  the project's folder; without it the engine's own sandbox game
# --engine   the engine (default: the one this script is in)
# --out      gets lib/, java/ (SDL's part of the app) and VulkanShaders/
# --config   Release (default) or RelWithDebInfo
#
# ENGINE_ANDROID_ABIS: the processors, "arm64-v8a x86_64" (phones; the emulator and Chromebooks).
# The SDK is in ~/.cache/engine-builds/android; ANDROID_HOME names another one.
set -euo pipefail
ndk_version=30.0.16248370 build_tools=37.0.0 api=36 oldest=29
image="system-images;android-36;google_apis;x86_64" phone=engine-test
abis=(${ENGINE_ANDROID_ABIS:-arm64-v8a x86_64})
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

sdk() { echo "${ANDROID_HOME:-$cache/android}"; }
missing() {
  local one
  for one in ninja cmake git rsync python3 javac keytool unzip; do command -v "$one" > /dev/null || echo "$one"; done
  [ -f "$(sdk)/platforms/android-$api/android.jar" ] && [ -x "$(sdk)/build-tools/$build_tools/aapt2" ] || echo "Android SDK"
  [ -f "$(sdk)/ndk/$ndk_version/build/cmake/android.toolchain.cmake" ] || echo "Android NDK"
}
sdk_manager() {
  local home; home=$(sdk)
  if [ ! -x "$home/cmdline-tools/latest/bin/sdkmanager" ]; then
    mkdir -p "$home/cmdline-tools"
    curl -fsSL -o "$home/tools.zip" https://dl.google.com/android/repository/commandlinetools-linux-17093898_latest.zip
    echo "004febf4fc1c08a429c3a8bb9811ce5b48c69652  $home/tools.zip" | sha1sum -c - > /dev/null
    unzip -q "$home/tools.zip" -d "$home/cmdline-tools/new" && mv "$home/cmdline-tools/new/cmdline-tools" "$home/cmdline-tools/latest"
    rm -rf "$home/tools.zip" "$home/cmdline-tools/new"
  fi
  ANDROID_HOME="$home" "$home/cmdline-tools/latest/bin/sdkmanager" "$@"
}
setup() {
  local as=(); [ "$(id -u)" = 0 ] || as=(sudo)
  setup_compilers
  if command -v apt-get > /dev/null; then "${as[@]}" env DEBIAN_FRONTEND=noninteractive apt-get install -y openjdk-17-jdk-headless unzip curl
  elif command -v pacman > /dev/null; then "${as[@]}" pacman -S --needed --noconfirm jdk17-openjdk unzip curl
  elif command -v dnf > /dev/null; then "${as[@]}" dnf install -y java-17-openjdk-devel unzip curl; fi
  sdk_manager "platform-tools" "platforms;android-$api" "build-tools;$build_tools" "ndk;$ndk_version"
}
setup_emulator() {
  sdk_manager "platform-tools" "emulator" "$image"
  echo no | ANDROID_HOME="$(sdk)" "$(sdk)/cmdline-tools/latest/bin/avdmanager" create avd --force --name "$phone" --package "$image" --device pixel_7
}

pack() { python3 "$here/pack_android.py" --sdk "$(sdk)" "$@"; }

# The connected phone, else the emulator, started when it is not running yet.
find_phone() {
  local adb="$(sdk)/platform-tools/adb" serial
  serial=$("$adb" devices | awk '$2 == "device" { print $1; exit }')
  if [ -z "$serial" ]; then
    [ -d "${ANDROID_AVD_HOME:-$HOME/.android/avd}/$phone.avd" ] ||
      { echo "No phone is connected and there is no emulator ('engine target setup Android --emulator --yes', or tools/build_android.sh --setup-emulator)." >&2; return 1; }
    echo "Starting the emulator..." >&2
    ANDROID_HOME="$(sdk)" setsid nohup "$(sdk)/emulator/emulator" -avd "$phone" -no-snapshot -no-boot-anim -no-metrics -gpu swiftshader \
      ${ENGINE_ANDROID_EMULATOR_OPTIONS:-} > "$cache/android-emulator.log" 2>&1 < /dev/null &
    timeout 300 "$adb" wait-for-device || { tail -5 "$cache/android-emulator.log" >&2; return 1; }
    until [ "$("$adb" shell getprop sys.boot_completed 2> /dev/null | tr -d '\r')" = 1 ]; do sleep 2; done
    serial=$("$adb" devices | awk '$2 == "device" { print $1; exit }')
  fi
  echo "$serial"
}
run() {
  local app=$1 id=$2 adb="$(sdk)/platform-tools/adb" serial list=; shift 2
  serial=$(find_phone)
  "$adb" -s "$serial" install -r "$app" > /dev/null || { echo "The app was not installed on $serial." >&2; return 1; }
  # A comma ends an argument for am; one inside an argument needs a backslash.
  for one in "$@"; do one=${one//,/\\,}; list="${list:+$list,}$one"; done
  "$adb" -s "$serial" shell am force-stop "$id"
  "$adb" -s "$serial" shell "am start -n '$id/engine.game.GameActivity' ${list:+--esa arguments '$list'}" > /dev/null
  echo "Started $id on $serial. Its output: adb -s $serial logcat -s Game"
  # Windows stops its Linux, and the emulator in it, when nothing it started there runs any more.
  if [[ $serial == emulator-* ]] && grep -qi microsoft /proc/version; then
    while pgrep -f emulator/qemu > /dev/null; do sleep 5; done
  fi
}

. "$here/build_common.sh"
case ${1:-} in
  --setup-emulator) setup_emulator; exit ;;
  --run) shift; run "$@"; exit ;;
esac
read_options "$@"
prepare_sources
for abi in "${abis[@]}"; do
  build="$work/build-android-$abi-$config"
  compile "$build" cmake -DCMAKE_TOOLCHAIN_FILE="$(sdk)/ndk/$ndk_version/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI="$abi" -DANDROID_PLATFORM="android-$oldest" -DANDROID_STL=c++_static -DENGINE_PORTABLE_EXPORT=ON
  if [ -n "$out" ]; then
    mkdir -p "$out/lib/$abi"
    "$(sdk)/ndk/$ndk_version/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" -o "$work/$target.stripped" "$build/$config/lib$target.so"
    cp "$work/$target.stripped" "$out/lib/$abi/lib$target.so"
    echo "Built $out/lib/$abi/lib$target.so (with symbols: $build/$config/lib$target.so)"
  fi
done
if [ -n "$out" ]; then
  rm -rf "$out/VulkanShaders" "$out/java"
  cp -r "$build/VulkanShaders" "$out/VulkanShaders"
  sdl=$(sed -n 's/^SDL3_SOURCE_DIR:STATIC=//p' "$build/CMakeCache.txt")
  cp -r "$sdl/android-project/app/src/main/java" "$out/java"
fi
