# Decks4All 1.31

This is the performance-focused follow-up to the frozen 1.3 release.

## Optimization

- Desktop and Android native builds use `-O3`, matching the handheld build.
- UI frame pacing now sleeps coarsely and finishes against a monotonic deadline,
  reducing visible jog/waveform cadence wobble without changing audio processing.
- Single-deck `SELECT+X` now toggles the HPF lock, including through the
  library-sharing control transport.
- The single-deck MIXER tile has a display-only channel/FX/HPF/EQ status panel
  above the clickable MIXER control.
- The audio engine and sync/control behavior are unchanged in this release.

## Validation

- Host smoke test passed.
- Player, layout, hotcue, mapping, resize, feature, DVS, cover-art and key-lock
  regression tests passed.
- PortMaster, Linux, Windows, macOS arm64 and Android packages built.

The UDP integration test could not bind its test ports in the restricted build
environment; run `make checks` on a normal host to repeat that network test.
