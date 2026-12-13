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
