# AUTOMIX and VS COMPUTER for decks4all 1.34

A contribution to decks4all by Monton (Monton Collective), offered under the
same licence as decks4all: GPL-3.0-or-later.

## What it adds

One new row in **Settings > Automix** (after Play quantize). It is not saved,
so every launch starts with it OFF.

| Value | What the computer does |
|---|---|
| OFF | Nothing. |
| AUTOMIX | Runs both decks. Picks the next unplayed, analysed track from the folder on screen whose tempo is within 8% (or half/double), loads it on the free deck and mixes it in on a phrase. |
| VS COMPUTER (CPU on deck A / B) | Owns one deck and plays against you. It never touches your deck or the crossfader. |

### AUTOMIX

1. Reads the LOW band of the waveform the analysis already keeps, bar by bar,
   to find the intro, the outro and the breaks.
2. Plans the mix: incoming intro length (8 to 24 bars) and an exit point on
   the playing track (a break after 4:00 on long tracks, otherwise the outro).
3. Starts the incoming track on a downbeat with SYNC and Play quantize, bass
   killed, crossfader still on the playing side.
4. Moves the crossfader to the centre, swaps the bass over the last bar before
   the exit, moves the crossfader over in 8 bars, pauses the old deck, gives
   its LOW EQ back and turns SYNC off on the new one.

If you move the crossfader, press PLAY or change a loop on a deck it is
driving, it steps back ("hands off") and gives any bass it pulled back
gently. It picks up again once only one deck is playing.

**Off in multiplayer:** on a one-deck multiplayer layout or with Share Library
on, AUTOMIX shows a toast and does nothing.

### VS COMPUTER

The computer brings its track in with its own channel fader and its own LOW
EQ, then turns its SYNC off so your next load cannot pull its tempo. At its
outro it fades itself out if you are playing, or loops one bar ("your turn")
until you start a track with SYNC on.

VS COMPUTER needs both decks on the same screen, so it is off on a one-deck
multiplayer layout and on a Share Library client. Kim asked for a "vs the
computer" mode for auto play in multiplayer. This is that mode for two-deck
play. Running the computer's deck on a second handheld would need engine
work, and that is Kim's call.

## Files

- `src/automix.c` (new)
- `src/od2.h`: `SET_AUTOMIX`, `int automix` in `Settings`, prototypes
- `src/settings.c`: the Settings row
- `src/main.c`: `automix_tick()` in both loops, test commands `automix=N` and `amlog`
- `src/ui.c`: a credits line
- `Makefile`: `src/automix.c` in `SRC`

## Testing it headless

```sh
make host
OD2_TEST=1 OD2_DATA=/tmp/d OD2_MUSIC=/path/to/folder OD2_LOAD_A="/path/to/folder/track.wav" \
OD2_SECONDS=300 SDL_AUDIODRIVER=dummy \
OD2_SCRIPT="0:waitlib,0.1:A.play,0.2:xfade=0,0.3:automix=1,200:amlog,240:amlog" \
./build/decks4all.host
```

`automix=N` sets the mode (0 OFF, 1 AUTOMIX, 2 VS on A, 3 VS on B) and
`amlog` logs the state, both decks and the crossfader. Results on three
synthetic house tracks (122 to 125 BPM):

- AUTOMIX: the incoming deck started 0.4 ms off the playing deck's beat, mixed
  over, then loaded and started the third track 0.1 ms off.
- VS on B: the computer faded its deck in, then looped a bar when the human's
  track ended.
- Crossfader moved by hand mid-mix: "hands off", bass given back, next mix
  armed.
- `single_deck = 2`: both modes stay idle.

On real music it was also tested at 1080p with speakers on Windows.

## Expressive style, glitch, and live tempo

`settings.conf` (saved; missing keys keep the defaults, so an old file
behaves exactly as the classic mix above):

```
automix_style = classic
automix_intensity = 70
glitch_amount = 0
automix_target_bpm = 0
```

`automix_style` is `classic` or `expressive`. Intensity is 0..100 and only
changes expressive moves (0 is always the classic blend). `glitch_amount`
0..100 is the glitch layer and defaults to off. `automix_target_bpm` 0 is
off; otherwise, between mixes, the leader's pitch drifts toward that BPM at
about 0.04 % per second so a set stuck near 115 can climb back toward 130.
The ±8 % track picker follows the leader's effective BPM, so the window
moves with the drift.

Expressive transitions, chosen per mix from phrase position, bass energy,
BPM delta and Camelot distance, with a penalty on the style just used:
blend (the classic curve), bass swap on the LOW EQ, a 4-then-2-then-1 beat
loop roll, echo out, a filter sweep (HPF on the way out, or an LPF opening
on the way in), and glitch. Hot cues 1/2/3 are filled only when empty:
mix-in, first drop, main break. The incoming deck is cued at the mix-in
point. Loops, FX, reverse, scratch and the tape-stop that automix starts
are owned: they do not count as hands off, and they are always returned to
dry (type restored, amount 0, loop off, brake off), including on skip,
track end, error and hands off.

Glitch accents (stutter 1/4→1/8→1/16, gate, crush, tape-stop, reverse
slice, buffer scratch) are beat-quantized, at most 2 bars, and at least 16
bars apart. A glitch transition is at most 4 bars. `glitch_amount` 0
disables both.

Live tempo commands are lines in `<data>/remote_set.txt` (on Windows,
`%APPDATA%\decks4all\remote_set.txt`). The app polls about 10 times a
second, applies the lines it knows, and writes any other line back:

```
tempo A 4
tempo_nudge B -0.5
```

`tempo` is an absolute pitch percent. `tempo_nudge` adds percentage points.
Both are clamped to that deck's pitch range (default ±16 %). A command for
a deck that is inside a mix, or inside an automix glitch, is held and
applied when that deck is free. It does not count as hands off. The same
folder's `remote_state.json` gains `automix_transition`, `automix_glitch`,
`automix_state`, `automix_hot_cues`, `automix_bpm` and `automix_target_bpm`
without removing existing keys. `remote_fx.txt` is not read or written.

Headless checks: `sh test/automix_expressive.sh` after `make host`.
