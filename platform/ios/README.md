# decks4all for iPhone

This developer build targets physical arm64 iPhones running iOS 15 or later.
It uses one landscape screen. Debug and Release builds share the C engine
and SDL2 with the other platforms.

## Install on a test phone

1. On a Mac with Xcode and CMake, run `make ios-project` at the repo root.
   The script checks the SHA-256 digest of SDL 2.32.10, reusing the Android
   source archive if available. It patches a separate copy in `build/ios`
   to connect SDL to the [UIKit scene lifecycle](https://developer.apple.com/documentation/uikit/transitioning-to-the-uikit-scene-based-life-cycle).
2. Open `build/ios/decks4all.xcodeproj`. Choose the **decks4all** target
   and select your Team in **Signing & Capabilities**. Leave automatic signing
   enabled. If the bundle identifier is taken, use a unique one for both phones.
3. Select the **decks4all** scheme, connect and select the iPhone, and press
   Run. Follow Xcode's pairing and Developer Mode prompts if shown. Repeat
   with the second phone. Regenerating the project can reset signing choices.

For an unsigned Release build check, run `make ios`. The result is
`build/ios/Release-iphoneos/decks4all.app`. Use Xcode Run for installation.
The project links a device-only SDL library and does not target Simulator.

## First set

- Launch once to create the Music folder. In Files, copy local audio files
  into **On My iPhone → decks4all → Music**. Return to the browser to see
  the tracks. Tap Folders to rescan if you copied files while on the player.
  Standalone playback needs local files. A remote controller uses the tracks
  on its host. See Apple's [file sharing settings](https://developer.apple.com/documentation/bundleresources/information-property-list/uifilesharingenabled).
- Tap the left half of a track to load A or the right half to load B.
  **Browse** returns to the library. The footer pages through long lists.
  To try one deck, use **Settings → Layout → Deck mode**. In standalone
  Single Deck, the right half of a row selects a reference.
- Drag the scrolling waveform under the fixed playhead. While paused, drag
  left to search forward or right to rewind. Distance follows waveform zoom
  and tempo. While playing, slide left to speed up or right to slow down.
  Normal jog bends playback by up to 10%. Vinyl mode follows the engine's
  scratch behavior. Lift or stop moving to release the jog.
- Try dragging both local decks at once, including one paused and one playing.
  Drag the crossfader between A and B. Check that opening Browse, switching
  apps, and returning leaves neither jog active. Audio pauses outside the app.

## Connect to a Mac host

1. Put both devices on the same Wi-Fi network. In **Settings → Layout**,
   choose **Double Deck Host** for one deck per phone, or **Double Deck
   Multiplayer** for both decks on each phone.
2. In **Settings → Sync over WiFi**, select **Host** on the Mac and press
   **Connect**. The Mac advertises its session over Bonjour. Use a different
   session number for each host on the same network.
3. Match the Mac's session on the iPhone. Select **Deck A** on the first
   phone and **Deck B** on the second. Tap **Connect**. Allow Local Network
   access on both devices if prompted. The phone finds the host automatically.
4. Check for the Mac's address and round-trip time under **Status**. Open
   **Browse** to see the host library. **Settings** stays accessible there
   even when disconnected.
5. Use 1.5.7 on both devices. Tap a tab or folder to change the shared view
   on the host and all controllers. Tap a track to load your assigned deck.
   In Double Deck Multiplayer, tap the left half for A or the right for B.
   Drag the scrolling waveform to seek when paused or jog while playing.
   Audio plays on the Mac.

Bonjour uses the declared `_decks4all._udp` service. Once discovered, players
send sync packets directly over UDP. If the phone keeps searching, check the
session and enable decks4all in **Settings → Privacy & Security → Local Network**.
For an older host or a network that blocks Bonjour, tap the **Status** row
while searching and enter the Mac's Wi-Fi IPv4 address. You can find it in
**System Settings → Wi-Fi → Details → TCP/IP** on the Mac.

## Verification

Run `sh test/bonjour.sh` on a Mac with SDL2 to test a host and two controllers
using Bonjour with UDP broadcast disabled. Use `make host && sh test/touch.sh`
with SDL2 and FFmpeg for offline gesture
and audio checks. Run `sh test/remote_touch.sh` for host browser, loading,
seek and jog checks with regular library packets dropped. On both phones,
check launch, the screen edges in both
landscape orientations, Files refresh, jog sensitivity, and audio recovery
after interruptions. External audio, MIDI, DVS, Wi-Fi and hardware latency
still need device testing.
