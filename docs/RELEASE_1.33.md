# Decks4All 1.33

This release fixes the FX settings workflow across handheld and desktop UI:

- all four FX slots now address the correct deck and stick direction;
- status panels reflect the configured runtime FX;
- settings rows support hover selection and mouse-wheel scrolling;
- lower settings, including Play button quantization, are reachable on short
  screens and macOS/desktop windows.

Artifacts were built from the same 1.33 source tree for PortMaster ARM64,
Linux x86_64, Windows x86_64, Android, macOS arm64, and source distribution.

The Wi-Fi integration test requires an available local UDP port. Device-level
audio and controller validation still requires the physical handheld hardware.
