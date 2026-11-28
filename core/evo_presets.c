/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the Revolver authors */
/* Factory patches. Each is a list of (parameter, value) pairs applied over the defaults; a first number of 128 + lane*16 + step
 * sets a sequencer step instead; 255 ends the list. Designed on a computer without the Evolver to compare against:
 * they are starting points to be tuned by ear. */
#include "evo_core.h"

#define P(n, v) EVO_##n, (v)
#define S(lane, step, v) (uint8_t)(128 + (lane) * 16 + (step)), (v)
#define END 255

static const uint8_t PRESET_INIT[] = { END };

static const uint8_t PRESET_FATBASS[] = {
    P(OSC1_LEVEL, 55), P(OSC2_LEVEL, 55), P(OSC2_FINE, 53), P(OSC1_FINE, 48),
    P(OSC3_FREQ, 48), P(OSC3_LEVEL, 60), P(OSC3_WAVE, 0),
    P(FILT_FREQ, 34), P(RESONANCE, 30), P(FILT_ENV_AMT, 99 + 55), P(FILT_DEC, 55), P(FILT_SUS, 15), P(FILT_KEY, 36),
    P(VCA_DEC, 70), P(VCA_SUS, 80), P(VCA_REL, 30), P(OUT_PAN, 1), P(KEY_MODE, 4),
    P(DISTORTION, 22), P(HPF, 8),
    END };

static const uint8_t PRESET_SYNCLEAD[] = {
    P(OSC_SYNC, 1), P(OSC1_LEVEL, 45), P(OSC2_LEVEL, 0), P(OSC2_FREQ, 67),
    P(ENV3_DEST, 2), P(ENV3_AMT, 99 + 22), P(ENV3_DEC, 78), P(ENV3_SUS, 35),
    P(LFO1_FREQ, 62), P(LFO1_AMT, 4), P(LFO1_DEST, 5),
    P(FILT_FREQ, 105), P(RESONANCE, 15), P(FILT_ENV_AMT, 99 + 20), P(FILT_DEC, 70), P(FILT_SUS, 70),
    P(GLIDE1, 18), P(GLIDE2, 18), P(KEY_MODE, 4), P(VCA_REL, 45),
    P(DLY1_TIME, 100), P(DLY1_LEVEL, 30), P(DLY_FB_IN, 35), P(DISTORTION, 12),
    END };

static const uint8_t PRESET_FMBELL[] = {
    P(OSC1_LEVEL, 0), P(OSC3_LEVEL, 65), P(OSC3_WAVE, 0), P(OSC4_FREQ, 79), P(OSC4_WAVE, 0), P(OSC4_LEVEL, 0),
    P(FM_4_3, 28), P(ENV3_DEST, 16), P(ENV3_AMT, 99 + 40), P(ENV3_DEC, 84), P(ENV3_SUS, 0),
    P(FILT_FREQ, 164), P(FILT_ENV_AMT, 99), P(VCA_DEC, 88), P(VCA_SUS, 0), P(VCA_REL, 80), P(FILT_POLES, 0),
    P(DLY1_TIME, 120), P(DLY1_LEVEL, 35), P(DLY_FB_IN, 45), P(DLY2_TIME, 85), P(DLY2_LEVEL, 25),
    END };

static const uint8_t PRESET_RING[] = {
    P(OSC1_LEVEL, 0), P(OSC3_LEVEL, 50), P(OSC3_WAVE, 2), P(OSC4_FREQ, 66), P(OSC4_WAVE, 2), P(OSC4_LEVEL, 50),
    P(RING_4_3, 70), P(RING_3_4, 70),
    P(FILT_FREQ, 88), P(RESONANCE, 30), P(FILT_ENV_AMT, 99 + 55), P(FILT_DEC, 55), P(FILT_SUS, 0),
    P(VCA_DEC, 60), P(VCA_SUS, 0), P(VCA_REL, 55), P(OUT_PAN, 1),
    P(FB_FREQ, 24), P(FB_AMT, 30), P(DISTORTION, 18),
    END };

static const uint8_t PRESET_ACID[] = {
    P(OSC1_LEVEL, 75), P(FILT_FREQ, 30), P(RESONANCE, 72), P(FILT_ENV_AMT, 99 + 58), P(FILT_DEC, 48), P(FILT_SUS, 0), P(FILT_KEY, 20),
    P(VCA_DEC, 52), P(VCA_SUS, 25), P(VCA_REL, 20), P(GLIDE1, 14), P(GLIDE2, 14), P(GLIDE3, 14), P(GLIDE4, 14),
    P(TEMPO, 126), P(CLK_DIV, 6), P(SEQ1_DEST, 1), P(SEQ2_DEST, 20),
    S(0, 0, 0), S(0, 1, 0), S(0, 2, 12), S(0, 3, 0), S(0, 4, 7), S(0, 5, 0), S(0, 6, 10), S(0, 7, 0),
    S(0, 8, 3), S(0, 9, 0), S(0, 10, 12), S(0, 11, 7), S(0, 12, 0), S(0, 13, 0), S(0, 14, 5), S(0, 15, 0),
    S(1, 0, 8), S(1, 1, 0), S(1, 2, 26), S(1, 3, 0), S(1, 4, 0), S(1, 5, 14), S(1, 6, 0), S(1, 7, 34),
    S(1, 8, 4), S(1, 9, 0), S(1, 10, 22), S(1, 11, 0), S(1, 12, 0), S(1, 13, 18), S(1, 14, 0), S(1, 15, 30),
    P(DISTORTION, 20), P(DLY1_TIME, 160), P(DLY1_LEVEL, 28), P(DLY_FB_IN, 30),
    END };

static const uint8_t PRESET_PAD[] = {
    P(OSC1_LEVEL, 42), P(OSC1_FINE, 46), P(OSC2_LEVEL, 42), P(OSC2_FINE, 54), P(OSC3_FREQ, 48), P(OSC3_LEVEL, 22), P(OSC3_WAVE, 24),
    P(FILT_FREQ, 72), P(RESONANCE, 10), P(FILT_SPLIT, 25), P(FILT_ENV_AMT, 99 + 28), P(FILT_ATK, 88), P(FILT_DEC, 90), P(FILT_SUS, 65), P(FILT_REL, 92),
    P(VCA_ATK, 84), P(VCA_DEC, 90), P(VCA_SUS, 100), P(VCA_REL, 94),
    P(LFO1_FREQ, 42), P(LFO1_AMT, 14), P(LFO1_DEST, 20), P(OUT_PAN, 0), P(KEY_MODE, 4),
    P(DLY1_TIME, 140), P(DLY1_LEVEL, 30), P(DLY2_TIME, 97), P(DLY2_LEVEL, 25), P(DLY_FB_IN, 40), P(SLOP, 2),
    END };

static const uint8_t PRESET_WOBBLE[] = {
    P(OSC1_LEVEL, 60), P(OSC2_LEVEL, 60), P(OSC2_FINE, 55), P(OSC3_FREQ, 48), P(OSC3_LEVEL, 50), P(OSC3_WAVE, 0),
    P(FILT_FREQ, 52), P(RESONANCE, 58), P(FILT_ENV_AMT, 99), P(FILT_SUS, 100),
    P(LFO1_FREQ, 155), P(LFO1_SHAPE, 0), P(LFO1_AMT, 22), P(LFO1_DEST, 20), P(TEMPO, 110),
    P(VCA_SUS, 100), P(VCA_REL, 30), P(KEY_MODE, 4), P(OUT_PAN, 1),
    P(DISTORTION, 28), P(HPF, 6),
    END };

static const uint8_t *const PRESETS[EVO_NPRESETS] = {
    PRESET_INIT, PRESET_FATBASS, PRESET_SYNCLEAD, PRESET_FMBELL, PRESET_RING, PRESET_ACID, PRESET_PAD, PRESET_WOBBLE,
};
const char *const EVO_PRESET_NAME[EVO_NPRESETS] = {
    "INIT", "FAT BASS", "SYNC LEAD", "FM BELL", "RING METAL", "ACID SEQ", "WARM PAD", "WOBBLE",
};

void evo_preset(evo_patch_t *pt, int n)
{
    const uint8_t *s = PRESETS[(n < 0 || n >= EVO_NPRESETS) ? 0 : n];
    evo_patch_init(pt);
    while (s[0] != END) {
        if (s[0] >= 128) pt->seq[(s[0] - 128) >> 4][(s[0] - 128) & 15] = s[1];
        else pt->p[s[0]] = s[1];
        s += 2;
    }
}
