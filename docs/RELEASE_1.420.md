# decks4all 1.420 · BPM and beatgrids

This release updates tempo detection, waveform bar lines and metronome accents.
Use the same build on the host and controllers to see matching bar lines.

**Known limitation**  Automatic beat and bar placement can be wrong even at the
correct BPM. Check the grid before performing. If a track reads at half or
double tempo, check the folder’s BPM range and try AUTO.

Older automatic analyses refresh the first time tracks are analyzed in this
version. Allow time for the library scan before playing a set. Saved grid edits
and imported grids retain priority. Use the editor's automatic grid option
only if you want to discard a manual correction.

The analyzer checks for repeated bass attacks in eight sections, looks for a
sharp leading edge, and checks whether the first sound lines up with recurring
onsets. The grid remains fixed tempo. A variable-tempo recording can drift,
and syncopated or weak accents can still require a manual downbeat.

## Validation

The local comparison used 101 MP3 files, including four stems, at 44.1 kHz.
The same files informed the tuning. No audio or private metadata is included.
Of 79 files with BPM tags, 74 matched within 0.15 BPM on 1.414 and 76 matched
on 1.420. Tags can contain errors and octave conventions differ.

For each file we compared the median timing offset of nearby attacks in the
first third with the last third using OD2_DEBUG_DRIFT. The count above 10 ms
fell from 15 to 9. This measures consistency and cannot identify an offbeat
grid by itself. Use make tempo-test for reproducible sample-timed tests with
known positions, including pickups, fractional BPM, silence and fast tracks.
