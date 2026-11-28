# Revolver: an Evolver-style engine for the M-VAVE FM-1

Revolver is a fork of [Felucca](https://github.com/hugelton/Felucca) (GPL-3.0-only). The goal is a new
synth engine, `EVOLVER`, that takes its character from the DSI Evolver: four oscillators per voice, a
resonant filter, with Felucca's own sequencer, modulation matrix and effects around it.

This is a fan project. It is not affiliated with or endorsed by Dave Smith Instruments / Sequential.

## Status

| Step | State |
| --- | --- |
| Engine code, `firmware/src/eng_evolver.c` | written, tested on a computer |
| Test host and audio renders, `tests/evolver_render.c` | done |
| Registered in `firmware/src/engines.c` and the UI | **not done**: the engine does not exist on the device yet |
| Built with the JieLi toolchain and flashed | **not done** |
| CPU measured on the FM-1 | **not done** |

Nothing here has been run on hardware.

## What the engine does

Four oscillators per voice, then a 12 dB/oct resonant low-pass.

- **Oscillators 1 and 2** are an analog-style pair, band-limited with polyBLEP (the routine in `dsp.c` that
  Felucca's other engines share). `WAVE` chooses: `SAW`, `SAW+P` (saw and pulse), `PLS` (two pulses, the
  width follows the SHP modulation), `TRI+S` (triangle and saw), `SUB` (saw and a square an octave below).
- **Oscillators 3 and 4** are a digital-style pair playing one of 12 waves (`DIGI`): sine, triangle, saw,
  square, 25 % pulse, sine+2nd, sine+3rd, organ, half sine, clipped sine, hollow, phase distortion.
  Oscillator 4 plays `RATIO` semitones above oscillator 3.
- `XMOD` above zero: oscillator 4 frequency-modulates oscillator 3 (FM). Below zero: ring modulation, the
  amount is how far the output moves from the plain mix towards the product. Zero: a plain mix.
- `MIX` blends the analog pair and the digital pair. `DTN` detunes the oscillators (cents).
- `CUT` and `RES` set the filter; the track's envelope and LFO routings to the filter move `CUT`.

| Page | Knobs |
| --- | --- |
| OSC | WAVE, DIGI, XMOD, RATIO |
| TONE | MIX, DTN, CUT, RES |

Voices are capped at 4 (`.poly = 4`) only as a CPU safeguard until it is measured on the device. The real
Evolver is monophonic (one voice with a left and a right channel), so this is not something it takes after.

## Not in this version

Feedback, a 24 dB filter, hard sync between the analog pair, oscillator slop. An engine has only 8
parameters, so some of these will need the host's controls or the engine's `post` hook.

## Testing on a computer

```
python3 tools/gen_tables.py build/tables.h
cc -O2 -std=c99 -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -Ibuild \
   -o build/evolver_render tests/evolver_render.c -lm

build/evolver_render phrases build/evolver     # one WAV per preset (normalised to a 70 % peak)
build/evolver_render level                     # one-voice level against ANALOG and TRIO
build/evolver_render sweep                     # 129,600 parameter / note combinations
build/evolver_render bench                     # host time per voice-block, relative to ANALOG
build/evolver_render tone OUT.wav NOTE SECS E0 E1 E2 E3 E4 E5 E6 E7 [FENV]
```

Build the same file with `-fsanitize=address,undefined -fno-sanitize-recover=all` and run `sweep` to check for
integer overflow. The host reproduces the firmware's voice envelope but not its voice allocator, master
effects or LFOs, so what it plays is the engine dry.

Results so far (computer, not hardware):

- Pitch within 0.4 cent of the target for every wave and oscillator set tested.
- Single-voice level in the range of ANALOG and TRIO.
- 129,600-case sweep (all waves, sets, extremes of every parameter, six notes): output stays under the
  design ceiling of a voice (94,866 per voice, the same path as ANALOG), no overflow or undefined behaviour
  under ASan/UBSan.
- Aliasing: about 25 dB cleaner than a naive sawtooth on high notes, not as clean as a fully band-limited saw.
- Relative CPU on the host: about 1.0 to 1.9 times ANALOG for most presets, 2.7 times for `GRIT ACID`
  (the `CLIP` wave is the most expensive). Host timing is only a rough guide to the FM-1's chip.

## Next

1. Register the engine (`engines.c`, `ENGINE_ORDER`, the counts the editor and stores use) and make the
   firmware build: append only, never reorder, as `engines.c` says.
2. Build with the JieLi toolchain, flash, and measure CPU headroom with the repo's budget tools.
3. Add features in order of value: feedback, then a 24 dB filter.

Back up your FM-1 and confirm you can return to the official firmware before flashing any custom build.
