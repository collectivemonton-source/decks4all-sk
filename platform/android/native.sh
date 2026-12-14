#!/bin/sh
set -eu
ROOT=$PWD
WORK=$ROOT/build/android
export TMPDIR="$WORK/tmp"
NDK="$WORK/android-ndk-r27d"
SDL="$WORK/SDL2-2.32.10"
abi=${1:-arm64-v8a}
dir="$WORK/native-$abi"
cmake -S "$SDL" -B "$dir" -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
 -DANDROID_ABI="$abi" -DANDROID_PLATFORM=android-26 -DCMAKE_BUILD_TYPE=Release \
 -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON -DSDL_STATIC=OFF -DSDL_TEST=OFF -DCMAKE_POLICY_VERSION_MINIMUM=3.5
cmake --build "$dir" --target SDL2 -j4
bin="$NDK/toolchains/llvm/prebuilt/darwin-x86_64/bin"
case $abi in
 arm64-v8a) cpu=aarch64;;
 x86_64) cpu=x86_64;;
 *) exit 2;;
esac
lib="$WORK/apk/lib/$abi"
mkdir -p "$lib"
cp "$dir/libSDL2.so" "$lib"
"$bin/${cpu}-linux-android26-clang" -O3 -std=gnu11 -fPIC -shared -fno-math-errno \
 -Wl,--no-undefined,-z,max-page-size=16384  -I"$dir/include-config-release/SDL2" -I"$dir/include" -I"$dir/include/SDL2" \
 $(make -s print-src) -L"$lib" -lSDL2 -llog -landroid -lm -o "$lib/libmain.so"
"$bin/llvm-strip" --strip-unneeded "$lib"/*.so
