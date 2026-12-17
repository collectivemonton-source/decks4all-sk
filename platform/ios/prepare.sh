#!/bin/sh
# Run from the repo root. Keep our scene changes out of Android's SDL source.
set -eu
work="$PWD/build/ios"
name=SDL2-2.32.10
tarball="$work/$name.tar.gz"
mkdir -p "$work"
if [ -f "build/android/$name.tar.gz" ]; then
    tarball="$PWD/build/android/$name.tar.gz"
elif [ ! -f "$tarball" ]; then
    curl -fL --retry 3 "https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/$name.tar.gz" -o "$tarball.tmp"
    mv "$tarball.tmp" "$tarball"
fi
printf '%s  %s\n' 5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165 "$tarball" | shasum -a 256 -c -
if [ ! -f "$work/$name/.patched" ] || [ platform/ios/sdl-scene.patch -nt "$work/$name/.patched" ]; then
    tar -xzf "$tarball" -C "$work"
    patch -d "$work/$name" -p1 < platform/ios/sdl-scene.patch
    touch "$work/$name/.patched"
fi
cmake -S "$work/$name" -B "$work/sdl" -G "Unix Makefiles" \
    -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos -DCMAKE_OSX_ARCHITECTURES=arm64 \
    -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
    -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST=OFF
cmake --build "$work/sdl" -j6
cmake -G Xcode -S platform/ios -B "$work" -DCMAKE_SYSTEM_NAME=iOS \
    -DCMAKE_OSX_SYSROOT=iphoneos -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0
