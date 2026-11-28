/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the Revolver authors */
/* Revolver core: a hardware-independent, Evolver-style monophonic synth voice in C99 integer maths.
 * No floating point, no allocation, no hardware headers: it builds with any C compiler, so it is tested on a
 * computer and then linked into the FM-1 firmware.
 *
 * Audio is rendered in blocks of EVO_BLK samples (control rate = sample rate / EVO_BLK).
 * Output is signed 16-bit-scale in int32 (soft-clipped to +-32767). Sample rate: EVO_TBL_FS (44100).
 *
 * Status: v0. Implemented: four oscillators, FM/ring both ways, hard sync, noise, two filters with split,
 * three envelopes' worth of structure (filter and VCA), glide, key modes, pan, volume.
 * NOT yet: LFOs, Env3, mod matrix, sequencer, feedback, HPF, distortion, hack, delays, slop, external input. */
#pragma once
#include <stdint.h>
#include "evo_params.h"

#define EVO_BLK 32

typedef struct {
    uint8_t p[EVO_NPARAMS];
    uint8_t seq[4][16];          /* 0..100 values, 101 = reset, 102 = off (sequencer not yet used) */
} evo_patch_t;

typedef struct { int32_t lvl; uint8_t st; } evo_env_t;
typedef struct { int32_t s1, s2; } evo_svf_t;

typedef struct {
    evo_patch_t patch;
    /* oscillators */
    uint32_t ph[4];
    int32_t  last3, last4;       /* previous-sample outputs for cross modulation */
    int32_t  cur[4];             /* glided pitch of each oscillator, 1/256 semitone */
    int32_t  bend;               /* 1/256 semitone */
    /* filters, left and right, two stages each */
    evo_svf_t f[2][2];
    /* envelopes */
    evo_env_t ef, ea;
    /* keys */
    uint8_t  held[16], held_vel[16], nheld;
    uint8_t  note, vel;          /* sounding note and velocity */
    uint8_t  gate, legato;
    /* modulation */
    evo_env_t e3;
    uint16_t e3_wait;            /* control blocks until envelope 3 starts (its delay) */
    uint32_t lfo_ph[4];
    int32_t  lfo_sh[4];          /* sample-and-hold value of the random shape */
    int32_t  lfo_fm[4], lfo_am[4];   /* modulation of each LFO's rate and amount, from the previous block */
    uint32_t lfo_sync_inc[4];
    uint8_t  lfo_sync_key[4];
    uint8_t  ctl[4];             /* mod wheel, pressure, breath, foot: 0..127 */
    int32_t  bendraw;            /* pitch bend as a source, Q15 */
    /* effects */
    evo_svf_t hp[2][2];
    int16_t  fbl[2][4096];       /* feedback delay lines, left and right */
    int16_t  dly[2][8192];       /* the three delay taps share this line */
    uint16_t fbw, dw;
    int32_t  dtap[2];            /* delay output of the previous sample, for the feedback to the filter */
    int32_t  slop[4];            /* oscillator drift, 1/256 semitone */
    int32_t  hack_hold[2];
    uint8_t  hack_cnt;
    uint8_t  lite;               /* CPU safety: 1 = effects bypassed, 2 = also 2-pole filter (set by the host when it runs out of time) */
    /* sequencer */
    uint32_t seq_ph;             /* step clock phase: wraps once per step */
    uint8_t  seq_run, seq_first, seq_on_gate, seq_pos[4];
    uint32_t rng;
} evo_t;

void evo_patch_init(evo_patch_t *p);
void evo_init(evo_t *e);
#define EVO_NPRESETS 8
extern const char *const EVO_PRESET_NAME[EVO_NPRESETS];
void evo_preset(evo_patch_t *p, int n);      /* factory patch n, over the defaults (core/evo_presets.c) */
void evo_set(evo_t *e, int idx, int value);          /* clamps to the parameter's range */
void evo_note_on(evo_t *e, int note, int vel);
void evo_note_off(evo_t *e, int note);
void evo_all_off(evo_t *e);
void evo_bend(evo_t *e, int v14);
void evo_seq_start(evo_t *e);                           /* from the first step */
void evo_seq_stop(evo_t *e);
void evo_seq_set(evo_t *e, int lane, int step, int v);  /* v 0..100 = value, 101 = rst (ends the sequence), 102 = oFF */
int  evo_seq_pos(const evo_t *e, int lane);             /* the step each lane is on */
void evo_ctl(evo_t *e, int which, int v);              /* 0 mod wheel, 1 pressure, 2 breath, 3 foot; 0..127 */                     /* 0..16383, 8192 = centre */
/* n must be a multiple of EVO_BLK */
void evo_render(evo_t *e, int32_t *out_l, int32_t *out_r, uint32_t n);
