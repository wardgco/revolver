# Revolver core

A hardware-independent Evolver-style voice in C99 integer maths (`core/`). It has no hardware code, so it is
built and tested on a computer, then linked into the FM-1 app. **Nothing here has run on the FM-1.**

## Status (v0)

| Part | State |
| --- | --- |
| 128 program parameters, numbered and ranged as in the manual | done (`core/evo_params.h`) |
| Oscillators 1, 2 (saw, triangle, saw/tri, pulse width 0-99; polyBLEP) | done |
| Oscillators 3, 4 (128-wave bank of our own, interpolated) | done |
| FM and ring mod 4>3 and 3>4, hard sync 2>1, noise | done |
| 2 or 4-pole low-pass per channel, split, key, envelope, velocity | done |
| Filter and VCA envelopes (exp/lin), glide, key modes 0-5, bend, pan, volume | done |
| LFOs 1-4 (5 shapes, key sync, tempo sync), Env3 with delay, 4 mod slots, velocity/wheel/pressure/breath/foot routings | done (v0.2, host-tested) |
| Sequencer 4x16, clock, trigger modes | **not yet** (sources 1-4 read 0) |
| Feedback, grunge, HPF, distortion, output/input hack, 3 delays, slop, external input | **not yet** |
| Wave user slots, program storage/SysEx | **not yet** |

## Assumptions (the manual does not give these; tune by ear)

- Osc frequency value p sounds MIDI note p when you play note 60.
- Filter value is in semitones, 164 = 16.7 kHz; envelope 99 sweeps the whole range; key amount 72 = 1 step per note.
- Envelope times (1 ms to 14 s) and glide times are our own curves (`tools/gen_evo_tables.py`).
- Key modes 0/1 low, 2/3 high, 4/5 last note; odd values retrigger. Pan 0 stereo, 3 mono, 6 reversed.
- The 128 waves are our own families (sine/saw/square/pulse, harmonic pairs, tilts, formants, folds, phase distortion),
  not the Evolver's. Waves 96-127 are user slots (copies of 0-31 for now).
- The filter is a clean trapezoidal SVF, not a model of the Evolver's analog filter. Cross-modulated digital oscillators
  are not band-limited and will alias at high pitch.

- Modulation scale: a source at full size with amount 99 moves oscillator pitch by 60 semitones, the filter by its whole
  164-step range, a level or amount by 99. LFO rate is 0.03 Hz * 2^(p/11.5) (to 245 Hz); the tempo-synced values
  151-160 are 32, 16, 8, 4, 2, 1, 1/2, 1/4, 1/8, 1/16 beats per cycle. LFO and Env3 run at the control rate, so the
  fastest LFO rates are coarse. Modulation of LFO rate/amount lags one block.
- Tables of destinations and sources: `docs/EVOLVER_TABLES.md`.

## Known limits of v0

The filter uses 64-bit maths and the analog oscillators divide at each edge: fine on a computer (about 470x real time
here), **unmeasured on the FM-1's chip** and to be optimised once measured.

## Build and test on a computer

```
python3 tools/gen_evo_tables.py core/evo_tables.h        # only if you change the tables
cc -O2 -std=c99 -Wall -Wextra -o build/evo_host core/test/evo_host.c core/evo_core.c -lm
build/evo_host test      # pitch within 3 cents (7 notes), release silence, key priority, 300-patch fuzz
build/evo_host fuzz 3000 # add -fsanitize=address,undefined to the cc line to check for overflow
build/evo_host bench
build/evo_host wav out.wav 48 4
```

Results: pitch error under 0.6 cent; 3000 random patches under ASan/UBSan with no errors, output always within 16 bits.

## Cloud build

`.github/workflows/build.yml` runs on every push: (1) the core tests with sanitizers, (2) the FM-1 `hwtest` example
built with JieLi's toolchain, downloaded on the GitHub runner (first run: succeeded, `hwtest.bin` 17,696 bytes,
`hwtest-exp.bin` 19,416 bytes, kept as the `hwtest` artifact on the run page). That proves the toolchain
and build scripts work in the cloud. It does **not** prove the images run: nothing has been flashed to a device.
