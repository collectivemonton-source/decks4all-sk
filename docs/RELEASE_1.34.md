# Decks4All 1.34

This release fixes the three-device multiplayer waveform guide. The desktop
host now sends the peak waveform data used by the Deck A and Deck B handheld
clients, so their deck wavetable shows the full beat pattern instead of only
red beat-marker lines.

It also makes the three individual beat-grid lines between bar markers opaque,
so the complete four-beat grid remains visible on handheld GLES renderers.

The host and existing two-player sync paths are unchanged.
