/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the Revolver authors. Built on the Felucca engine interface (Felucca-Engines, MIT). */
/* EVOLVER: four oscillators per voice into a resonant filter, in the spirit of the DSI Evolver's
 * oscillator section (a fan design, not a copy; not affiliated with Sequential / Dave Smith Instruments).
 *
 *   OSC 1, 2  analog style pair, band-limited (polyBLEP):  WAVE picks the set
 *               SAW    saw / saw
 *               SAW+P  saw / pulse
 *               PLS    pulse / pulse        (width follows the SHP modulation, PWM)
 *               TRI+S  triangle / saw
 *               SUB    saw / square an octave below
 *   OSC 3, 4  digital style pair, one of 12 waves (DIGI), OSC 4 RATIO semitones above OSC 3
 *               XMOD > 0   OSC 4 frequency-modulates OSC 3 (FM), the amount of the index
 *               XMOD < 0   OSC 3 x OSC 4 ring modulation, the amount of the blend
 *               XMOD = 0   a plain mix of the two
 *   MIX       analog pair <-> digital pair
 *   DTN       detune in cents: OSC 1 down, OSC 2 up, OSC 3 down, OSC 4 up (half as far)
 *   CUT, RES  trapezoidal state-variable low-pass (dsp.c), 12 dB/oct; the track's ENV / LFO -> FLT move CUT
 *
 * Not in this version (planned): feedback, a 24 dB filter, hard sync, oscillator slop.
 *
 * Voice state: ph[0..2] = OSC 1..3, s[4] = OSC 4's phase, s[0], s[1] = the filter. s[4] is in `keep`, so a
 * retrigger of a sounding voice does not restart OSC 4 (note_on sets it for a voice that was silent).
 * Fixed point only, no float, as the other engines. */

enum { EV_SAW, EV_SAWP, EV_PLS, EV_TRIS, EV_SUB, EV_NSETS };
enum { EW_SIN, EW_TRI, EW_SAW, EW_SQR, EW_P25, EW_S2, EW_S3, EW_ORG, EW_HALF, EW_CLIP, EW_HOLL, EW_PD, EW_N };

static const char *const N_EVO_WAVE[] = {"SAW", "SAW+P", "PLS", "TRI+S", "SUB"};
static const char *const N_EVO_DIGI[] = {"SIN", "TRI", "SAW", "SQR", "PL25", "S+2", "S+3", "ORG", "HALF", "CLIP", "HOL", "PD"};

/* a digital-style wave at phase ph (Q15 result, about +-32768). inc: the phase step, for the band limiting of
 * the saw and the pulses. With FM the phase is the modulated one, so those corrections are approximate. */
static inline int32_t evo_dwave(uint32_t w, uint32_t ph, uint32_t inc)
{
    switch (w) {
    case EW_TRI:
        return osc_tri(ph);
    case EW_SAW:
        return osc_saw(ph, inc);
    case EW_SQR:
        return osc_pulse(ph, inc, 0x80000000u);
    case EW_P25:
        return osc_pulse(ph, inc, 0x40000000u);
    case EW_S2:                                       /* fundamental + 2nd harmonic */
        return (sine_i(ph) * 2 + sine_i(ph << 1)) / 3;
    case EW_S3:                                       /* fundamental + 3rd harmonic */
        return (sine_i(ph) * 2 + sine_i(ph * 3u)) / 3;
    case EW_ORG:                                      /* drawbars: 1, 2 and 4 */
        return (sine_i(ph) * 2 + sine_i(ph << 1) + sine_i(ph << 2)) >> 2;
    case EW_HALF: {                                   /* half-rectified sine at 1.5x, its mean taken off */
        int32_t s = sine_i(ph);
        return (s < 0 ? 0 : s) * 3 / 2 - 15645;
    }
    case EW_CLIP:                                     /* a sine pushed into a soft clip */
        return softclip(sine_i(ph) * 4);
    case EW_HOLL:                                     /* sin(x) sin(3x): a hollow, odd-ish wave */
        return mulq15(sine_i(ph), sine_i(ph * 3u));
    case EW_PD:                                       /* phase distortion: the first half runs 1.5x faster; this
                                                       * wave's mean is -0.2122 of full scale: scaled to 27000/32768
                                                       * and re-centred (+5729), so the peaks stay inside +-32768 */
        return mulq15(sine_i(ph < 0x80000000u ? ph + (ph >> 1) : 0xC0000000u + ((ph - 0x80000000u) >> 1)), 27000) +
               5729;
    default:
        return sine_i(ph);
    }
}

/* increment of the base pitch plus semitones and cents, with the voice's fine factor (unison, TUNE) */
static inline uint32_t evo_inc(int32_t pitch16, int32_t semi, int32_t ct, int32_t fine)
{
    return cents_inc(pitch16 + semi * 16, ct, fine);
}

static void evo_note_on(track_t *t, voice_t *v)
{
    (void)t;
    v->ph[0] = 0;
    v->ph[1] = 0x40000000u;                           /* the analog pair a little apart */
    v->ph[2] = 0;                                     /* the digital pair starts together: the same FM attack each note */
    v->s[4] = 0;
    v->s[0] = v->s[1] = 0;                            /* filter */
}

static void evo_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    const int16_t *p = t->p;
    uint32_t set = (uint32_t)p[P_E0], dw = (uint32_t)p[P_E1], i;
    int32_t xmod = p[P_E2], ratio = p[P_E3], mix = p[P_E4], dtn = p[P_E5];
    int32_t cut = (p[P_E6] << 8) + m->cutoff + ((64 * (v->pitch16 - 60 * 16)) >> 4);
    int32_t reso = p[P_E7];
    uint32_t base = pitch_inc(clamp(m->pitch16, 0, 2047));
    int32_t fine = (base >> 12) ? (int32_t)(m->inc - base) / (int32_t)(base >> 12) : 0;
    uint32_t inc1 = evo_inc(m->pitch16, 0, -dtn, fine);
    uint32_t inc2 = set == EV_SUB ? evo_inc(m->pitch16, -12, dtn, fine) : evo_inc(m->pitch16, 0, dtn, fine);
    uint32_t inc3 = evo_inc(m->pitch16, 0, -(dtn >> 1), fine);
    uint32_t inc4 = evo_inc(m->pitch16, ratio, dtn >> 1, fine);
    uint32_t pw = 0x80000000u + ((uint32_t)clamp(m->shape - (64 << 8), -(60 << 8), 60 << 8) << 15);
    int32_t md = mix * 258, an = 32767 - md;          /* analog / digital levels, Q15 */
    int32_t fm = xmod > 0 ? xmod : 0, ring = xmod < 0 ? -xmod : 0;   /* FM index 0..63, ring blend 0..64 */
    uint32_t ph0 = v->ph[0], ph1 = v->ph[1], ph2 = v->ph[2], ph3 = (uint32_t)v->s[4];
    int32_t ic1 = v->s[0], ic2 = v->s[1];
    tsvf_t flt;
    if (set >= EV_NSETS)
        set = EV_SAW;
    if (dw >= EW_N)
        dw = EW_SIN;
    if (n > CTL)
        n = CTL;
    tsvf_coef(&flt, cut, reso);
    for (i = 0; i < n; i++) {
        int32_t a, b, c, d, s, y, ay;
        switch (set) {
        case EV_SAWP:
            a = osc_saw(ph0, inc1);
            b = osc_pulse(ph1, inc2, pw);
            break;
        case EV_PLS:
            a = osc_pulse(ph0, inc1, pw);
            b = osc_pulse(ph1, inc2, pw);
            break;
        case EV_TRIS:
            a = osc_tri(ph0);
            b = osc_saw(ph1, inc2);
            break;
        case EV_SUB:
            a = osc_saw(ph0, inc1);
            b = osc_pulse(ph1, inc2, 0x80000000u);
            break;
        default:
            a = osc_saw(ph0, inc1);
            b = osc_saw(ph1, inc2);
            break;
        }
        s = mulq15((a + b) >> 1, an);
        if (md) {
            d = evo_dwave(dw, ph3, inc4);                       /* OSC 4 (the modulator) */
            c = evo_dwave(dw, fm ? ph2 + (uint32_t)mul_wrap(d * fm, 2080) : ph2, inc3);   /* OSC 3, FM'd */
            if (ring) {                                         /* blend the plain mix towards the product */
                int32_t plain = (c + d) >> 1, prod = mulq15(c, d);
                c = plain + (((prod - plain) * ring) >> 6);     /* ring is 0..64; the difference is up to 65536 */
            } else if (fm) {
                c = mulq15(c + (d >> 1), 21845);                /* carrier, with the modulator a little under it */
            } else {
                c = (c + d) >> 1;
            }
            s += mulq15(c, md);
        }
        ph0 += inc1;
        ph1 += inc2;
        ph2 += inc3;
        ph3 += inc4;
        y = tsvf_lp(&flt, s >> 1, &ic1, &ic2);          /* the filter takes half scale; linear to 16000, then a soft knee */
        ay = y < 0 ? -y : y;
        if (ay > 16000) {
            ay = 16000 + (softclip((ay - 16000) * 2) >> 1);
            y = y < 0 ? -ay : ay;
        }
        out[i] += voice_amp(y * 2, m, i) * 2;
    }
    v->ph[0] = ph0;
    v->ph[1] = ph1;
    v->ph[2] = ph2;
    v->s[4] = (int32_t)ph3;
    v->s[0] = ic1;
    v->s[1] = ic2;
}

static const preset_t EVOLVER_PRESETS[] = {
    /* name, {WAVE, DIGI, XMOD, RATIO, MIX, DTN, CUT, RES}, {A D S R}, fenv, mono */
    {"EVO BASS", {4, 3, 0, 0, 40, 6, 52, 40}, {0, 55, 70, 25}, 50, 1, FX(15, 0, 10, 10), PAT(2)},
    {"SEQ LEAD", {0, 2, 0, 12, 60, 10, 78, 35}, {0, 60, 80, 30}, 35, 1, FX(10, 10, 45, 20), PAT(4)},
    {"FM BELL", {0, 0, 40, 14, 85, 4, 110, 10}, {0, 92, 0, 80}, 0, 0, FX(0, 20, 35, 55), PAT(7)},
    {"RING METAL", {2, 1, -50, 5, 64, 12, 85, 30}, {0, 80, 20, 60}, 15, 0, FX(0, 20, 30, 40), PAT(13)},
    {"ANALOG PAD", {0, 6, 0, 12, 40, 20, 62, 15}, {75, 90, 110, 90}, 10, 0, FX(0, 60, 20, 70), PAT(5)},
    {"ORGAN FM", {3, 7, 12, 12, 70, 6, 100, 5}, {0, 80, 100, 40}, 0, 0, FX(0, 30, 20, 40), PAT(6)},
    {"PWM STR", {2, 0, 0, 0, 25, 14, 70, 20}, {60, 80, 110, 85}, 8, 0, FX(0, 50, 20, 60), PAT(5)},
    {"PD PLUCK", {1, 11, 25, 12, 70, 8, 60, 45}, {0, 88, 0, 55}, 55, 0, FX(0, 20, 50, 30), PAT(3)},
    {"GRIT ACID", {0, 9, 20, 0, 50, 0, 50, 100}, {0, 55, 20, 30}, 48, 1, FX(20, 0, 45, 15), PAT(1)},
};

static const engine_t ENG_EVOLVER = {
    .name = "EVOLVER",
    .page_title = {"OSC", "TONE"},
    .edit = {
        {"WAVE", F_ENUM, 0, EV_NSETS - 1, 0, N_EVO_WAVE, 0},
        {"DIGI", F_ENUM, 0, EW_N - 1, 0, N_EVO_DIGI, 0},
        {"XMOD", F_BIPCT, -64, 63, 0, 0, 0},
        {"RATIO", F_SEMI, -24, 24, 12, 0, 0},
        {"MIX", F_PCT, 0, 127, 64, 0, 0},
        {"DTN", F_INT, 0, 50, 8, 0, "ct"},
        {"CUT", F_CUTOFF, 0, 127, 90, 0, 0},
        {"RES", F_PCT, 0, 127, 30, 0, 0},
    },
    .presets = EVOLVER_PRESETS,
    .npresets = NELEM(EVOLVER_PRESETS),
    .poly = 4,                   /* the real Evolver is monophonic (one voice, two channels); 4 is only a CPU cap until measured */
    .keep = 0x13,                /* s[0], s[1]: the filter; s[4]: OSC 4's phase */
    .note_on = evo_note_on,
    .render = evo_render,
    .knob = {P_E6, P_E7, P_E4, P_E2},
};
