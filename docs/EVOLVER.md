# Revolver: an Evolver-style engine for the M-VAVE FM-1

Revolver is a fork of [Felucca](https://github.com/hugelton/Felucca) (GPL-3.0-only). The goal is a new
synth engine, `EVOLVER`, that takes its character from the DSI Evolver: four oscillators per voice, a
resonant filter, feedback and distortion, with Felucca's own sequencer, modulation matrix and effects
around it.

This is a fan project. It is not affiliated with or endorsed by Dave Smith Instruments / Sequential.

## Status

Planning. Nothing here has been run on hardware yet.

## Design draft

- **Oscillators 1 and 2:** analog style (saw, triangle, pulse with width), band-limited.
- **Oscillators 3 and 4:** digital style, a set of waveforms, with a mode of plain mix, FM from 4 into 3,
  or ring modulation.
- **Filter, envelopes, LFOs, matrix, effects, sequencer:** supplied by the Felucca host.
- An engine has only 8 parameters on two edit pages (`P_E0`..`P_E7`), so some Evolver features will map to
  the host's controls or be left out.

## Constraints to measure, not assume

- Fixed-point integer C only (no float), as in `firmware/engines/`.
- CPU: Felucca's ANALOG engine uses about 17 % for 8 voices on one part. The EVOLVER engine must be
  measured before voice counts are promised.
- Per-voice state is `ph[3]` and `s[8]` in `voice_t`; a fourth oscillator phase must fit in `s[]` or in the
  part's engine memory.

## Plan

1. Write `firmware/src/eng_evolver.c` in the style of `eng_grain.c`.
2. Render test phrases with the host harness and listen before touching hardware.
3. Add it to `engines.c` (append to the engine table; never reorder).
4. Build, flash with the web installer, check CPU headroom, iterate.

Back up your FM-1 and confirm you can return to the official firmware before flashing any custom build.
