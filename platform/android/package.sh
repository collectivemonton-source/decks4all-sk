#!/bin/sh
# macOS ARM64 direct build. All build tools and debug signing material stay inside build/.
set -eu
W="$PWD/build/android"
export TMPDIR="$W/tmp" JAVA_HOME="$W/amazon-corretto-17.jdk/Contents/Home"
export PATH="$JAVA_HOME/bin:$W/android-15:$PATH"
a="$W/android-35/android.jar"
V=$(sed -n 's/^#define OD2_VERSION "\(.*\)"/\1/p' src/od2.h)
out="$PWD/dist/decks4all-$V-Android-debug.apk"
mkdir -p dist "$W/classes" "$W/res/drawable" "$W/apk" "$TMPDIR"
for abi in ${ABIS:-arm64-v8a x86_64}; do sh platform/android/native.sh "$abi"; done
cp platform/icons/decks4all.png "$W/res/drawable/icon.png"
aapt2 compile --dir "$W/res" -o "$W/res.zip"
aapt2 link -I "$a" --manifest platform/android/AndroidManifest.xml -o "$W/base.apk" "$W/res.zip"
# Android 14+ requires explicit receiver visibility for non-system broadcasts.
mkdir -p "$W/java"
cp "$W/SDL2-2.32.10/android-project/app/src/main/java/org/libsdl/app/"*.java "$W/java/"
sed -i.bak 's/mContext.registerReceiver(mUsbBroadcast, filter);/if (android.os.Build.VERSION.SDK_INT >= 33) mContext.registerReceiver(mUsbBroadcast, filter, android.content.Context.RECEIVER_NOT_EXPORTED); else mContext.registerReceiver(mUsbBroadcast, filter);/' "$W/java/HIDDeviceManager.java"
javac -encoding UTF-8 --release 8 -classpath "$a" -d "$W/classes" \
  "$W/java/"*.java platform/android/Player.java
jar cf "$W/app.jar" -C "$W/classes" .
d8 --min-api 26 --lib "$a" --output "$W/apk" "$W/app.jar"
mkdir -p "$W/apk/assets"
cp THIRD_PARTY.md LICENSE assets/OFL.txt assets/decks4all-splash.png cross/LICENSE-SDL2.txt "$W/apk/assets/"
(cd "$W/apk"; zip -q -0 -r ../base.apk classes.dex lib assets -x '*/._*')
zipalign -P 16 -f 4 "$W/base.apk" "$W/aligned.apk"
if [ ! -f "$W/debug.jks" ]; then
 keytool -genkeypair -keystore "$W/debug.jks" -alias androiddebugkey -keyalg RSA -keysize 2048 \
  -validity 3650 -storepass android -keypass android -dname 'CN=Android Debug,O=Android,C=US'
fi
apksigner sign --ks "$W/debug.jks" --ks-pass pass:android --out "$out" "$W/aligned.apk"
apksigner verify --verbose "$out"
zipalign -P 16 -c 4 "$out"
