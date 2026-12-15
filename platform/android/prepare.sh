#!/bin/sh
# Run from the repository root on Apple Silicon with CMake and macOS build tools.
set -eu
mkdir -p build/android/tmp
cd build/android
fetch() {
    url=$1
    file=${url##*/}
    [ -f "$file" ] || curl -fsSL --retry 2 -o "$file" "$url"
    echo "$2  $file" | shasum -a 256 -c -
    case "$file" in *.zip) unzip -oq "$file";; *.tar.gz) tar -xzf "$file";; esac
}
fetch https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-2.32.10.tar.gz 5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165
base=https://dl.google.com/android/repository
fetch "$base/android-ndk-r27d-darwin.zip" e69092f9d2bfa5d1199039980a14eb91c03cc971ab5c6968fc08a8e6b84e7bb7
fetch "$base/build-tools_r35_macosx.zip" 530cdbd1ec315e1477624d7ed2f0f2962108d69f36eddba5894cef9ea2cedb48
fetch "$base/platform-35_r02.zip" 0988cacad01b38a18a47bac14a0695f246bc76c1b06c0eeb8eb0dc825ab0c8e0
fetch https://corretto.aws/downloads/resources/17.0.21.1.2/amazon-corretto-17.0.21.1.2-macosx-aarch64.tar.gz 111f743800958e4b013f46a53c7f86dd43a0815a0ca8407a52ed699d2d855b60
