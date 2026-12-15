# Android developer build

Run `make android-tools` from the project root on Apple Silicon with CMake,
Xcode tools and Rosetta available. Review the Android SDK and NDK terms before
downloading. The preparation script downloads SDK 35, NDK r27d, SDL2 2.32.10
and Corretto 17 into build/android. Keep that directory on a volume with room
for the expanded tools. Run `make android` to build a debug-signed APK with
arm64-v8a and x86_64 libraries, minimum API 26. Use a release key and follow
the distribution licence requirements before publishing.

The app uses a separate package name. Allow audio library access for Music
or use the app's external files Music directory. Tap a track to load it.
The last quarter of a row selects the reference in standalone Single Deck.
Tap the right of the browser header for Settings and the left to exit.
The two halves of the footer page through tracks or move through settings.
In Settings, tap a row to change a value and the header to return.
A gamepad is recommended for mapping, double deck and grid editing.

A presentation-capable display is required for the second screen. Screen B
uses Android Presentation and a SurfaceView. The USB MIDI bridge opens the
first output port on one USB MIDI controller. The microphone permission is
requested when enabling DVS. The VM and physical dual-screen behavior still
need an on-device test.
