# Decks4All 1.3 alpha 2

Decks4All is a two-deck DJ player for R36 Ultra, R36T Max, desktop Linux,
macOS, Windows and Android.

## Highlights

- CDJ-style single-deck and double-deck layouts, including multiplayer WiFi
  operation and configurable mixer/double-screen layouts.
- WiFi sync with timestamped jitter buffering, dedicated network reception,
  beat-master handoff, peer artwork and diagnostic gap/drop counters.
- Grid Editor tap/hold START behavior: tap START plays or pauses, while holding
  START exposes hotcue controls. The same hotcue layer works in every mode.
- Theme-colored hotcue regions in the full-track overview and pressed-state
  feedback for gamepad, mouse/touch and mapped MIDI controls.
- Auto beat loops, beat jump, roll, slip, reverse, vinyl, key shift, memory
  cues, stems, gain, isolator EQ and mixer routing.
- Optional stereo DVS decoding and explicit rekordbox XML export/import.
- Native packages for PortMaster, Linux, Windows, macOS and Android.

## Downloads

- `decks4all-1.3-alpha2-PortMaster.zip`
- `decks4all-1.3-alpha2-Linux-x86_64.tar.gz`
- `decks4all-1.3-alpha2-Windows.zip`
- `decks4all-1.3-alpha2-macOS.zip`
- `decks4all-1.3-alpha2-Android-debug.apk`

## Important limits

Wireless audio is experimental and should be tested on a private LAN before a
performance. DVS requires physical timecode media and an audio interface.
Rekordbox support is limited to exported XML. Private databases, cloud access,
encrypted proprietary DJ protocols and branded SDKs are not bundled.

## Verification

The release was rebuilt from the same source for ARM, Android, Linux, Windows
and macOS. Host player, Grid Editor, feature, DVS/timecode and cover-art tests
pass. Both R36 handhelds were updated over SSH and verified with the ARM binary
checksum `ff2b9e3e9905cf53f7b44dfb4df2799e9662150caa4ea58635dbc6a4b0039f53`.
