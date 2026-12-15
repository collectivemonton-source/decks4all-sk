# Decks4All goal status

This is the implementation audit for the alpha 2 development brief. “Implemented”
means the code path exists and has an automated or build-level check. “Needs
hardware validation” means the code is present but the required physical device
or media is not available in the development environment.

## Implemented

- Single Deck, Single Deck Multiplayer, Double Deck and configurable mixer/layout
  modes, including the second-screen desktop path.
- APK-inspired single-deck header with both track titles, artwork and keys.
- Tap START play/pause in Grid Editor. Hold START exposes hot cues 1–8 in the
  editor and every performance mode. The default mapping is D-pad 1–4 and
  Y/X/B/A 5–8, and custom START-layer mappings remain authoritative.
- Theme-colored hotcue regions in the full-track overview and pressed-state
  feedback for mapped gamepad and MIDI controls.
- Dedicated WiFi network worker, timestamped jitter buffer, lock-free audio
  handoff, master transfer and peer beat/artwork guide.
- Android arm64/x86_64 packaging with v2/v3 signing, PortMaster ARM package,
  desktop builds and offline test mode.
- Three-second DECKS4ALL startup splash is bundled into PortMaster, Android,
  Linux, Windows and macOS resources. Desktop displays above 720p can opt into
  Big Resolution Mode: a mouse/touch-resizable 60/40 deck/browser workspace,
  browser collapse, top/bottom placement and persistent split settings.
- Stereo DVS decoder settings and xwax timecode implementation.
- Explicit rekordbox XML export/library import. Paths can be relocated with
  `OD2_REKORDBOX_MUSIC`; private databases and cloud/network library access are
  intentionally not implemented.
- FreeDJ-inspired beat jump, auto loop, roll, slip, reverse, vinyl and memory
  cue controls, plus stems, key shift, gain, EQ and mixer routing.

## Needs hardware validation

- Two-device WiFi audio under sustained play on both R36 Ultra and R36T Max,
  including repeated master handoff and Deck B stutter monitoring.
- Zoom U-24 routing, Launchkey MK3 learn/feedback, DVS timecode media and
  Android USB MIDI.
- Physical dual-screen handheld behavior and Android Presentation output.
- Interoperability with branded DJ equipment. The implementation accepts
  standards-based MIDI, RTP/UDP beat packets and receive-only DJ LINK-style
  beat data. It does not claim support for proprietary encrypted protocols.

## Deliberate boundaries

- No private rekordbox database parsing, cloud account access or live network
  sharing of rekordbox's proprietary database.
- No branded-device logo, protocol or SDK is bundled. Users must provide any
  required hardware and respect its licence and network terms.
- Wireless master remains experimental until it is tested with the intended
  interface on the target LAN. DVS remains unvalidated without timecode media.

## Verification commands

```sh
make host
sh test/player_test.sh
sh test/features.sh
sh test/cover_test.sh
make aarch64 port android
```

Use `test/sync_test.sh` only on a host where the UDP test port is available;
the production two-device path is validated on the handheld LAN.
