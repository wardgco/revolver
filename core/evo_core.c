/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the Revolver authors */
#include "evo_core.h"
#include "evo_tables.h"

/* no libc: the core must build freestanding */
static void evo_move(uint8_t *d, const uint8_t *s, int n)   /* for short, overlapping moves towards lower addresses */
{
    for (int i = 0; i < n; i++) d[i] = s[i];
}
/* 64-bit unsigned division by shift and subtract: the FM-1 toolchain has no __udivdi3 / __divdi3. Constant shifts only. */
static uint64_t evo_udiv64(uint64_t n, uint64_t d)
{
    uint64_t q = 0, r = 0;
    for (int i = 0; i < 64; i++) {
        r = (r << 1) | (n >> 63);
        n <<= 1;
        q <<= 1;
        if (r >= d) { r -= d; q |= 1u; }
    }
    return q;
}
/* The FM-1's CPU can leave a register wrong when a 32x32->64-bit multiply is inlined next to 16-bit loads
 * (felucca-bsp docs/CPU.md). So every 64-bit product lives in a small function of its own, used at once. */
#if defined(__GNUC__) || defined(__clang__)
#define EVO_NOINLINE __attribute__((noinline))
#else
#define EVO_NOINLINE
#endif
static EVO_NOINLINE int32_t mul8(int32_t a, int32_t b)  { return (int32_t)(((int64_t)a * b) >> 8); }
static EVO_NOINLINE int32_t mul15(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b) >> 15); }
static EVO_NOINLINE int32_t mul16(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b) >> 16); }
static EVO_NOINLINE int32_t mul20(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b) >> 20); }
static EVO_NOINLINE uint32_t mulhi(uint32_t a, uint32_t b) { return (uint32_t)(((uint64_t)a * b) >> 32); }

static void evo_zero(void *p, unsigned n)
{
    uint8_t *b = (uint8_t *)p;
    while (n--) *b++ = 0;
}

/* ---- assumptions (the manual does not state these; see docs/CORE.md) ----------------------------------
 * - Oscillator frequency value p sounds MIDI note p when the key played is MIDI note 60.
 * - Filter value is in semitones; 164 = 16.7 kHz. Envelope full amount (99) sweeps the whole 0..164 range.
 * - Filter key amount 72 = one filter step per semitone (the manual's "one semitone per note").
 * - Envelope times and glide rates are this project's own curves (tools/gen_evo_tables.py).
 * - Key modes: 0/1 low note, 2/3 high note, 4/5 last note; odd values retrigger on every new note.
 * - Out Pan: 0 stereo (osc1+3 left, osc2+4 right), 3 mono, 6 reversed stereo; in between blend.
 * ------------------------------------------------------------------------------------------------------ */

static int32_t clampi(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* ------------------------------------------------------------------ patch */
static const uint8_t PMIN[EVO_NPARAMS] = {
#define X(i, n, s, lo, hi, d) lo,
    EVO_PARAM_LIST(X)
#undef X
};
static const uint8_t PMAX[EVO_NPARAMS] = {
#define X(i, n, s, lo, hi, d) hi,
    EVO_PARAM_LIST(X)
#undef X
};
static const uint8_t PDEF[EVO_NPARAMS] = {
#define X(i, n, s, lo, hi, d) d,
    EVO_PARAM_LIST(X)
#undef X
};

void evo_patch_init(evo_patch_t *p)
{
    for (int i = 0; i < EVO_NPARAMS; i++) p->p[i] = PDEF[i];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 16; j++) p->seq[i][j] = 102;
}

void evo_init(evo_t *e)
{
    evo_zero(e, (unsigned)sizeof *e);
    evo_patch_init(&e->patch);
    e->bend = 0;
    e->rng = 0x1234567u;
    e->note = 60;
    e->vel = 100;
    for (int i = 0; i < 4; i++) e->cur[i] = 60 * 256;
}

void evo_set(evo_t *e, int idx, int value)
{
    if (idx < 0 || idx >= EVO_NPARAMS) return;
    e->patch.p[idx] = (uint8_t)clampi(value, PMIN[idx], PMAX[idx]);
}

/* ------------------------------------------------------------------ pitch */
static uint32_t pitch_inc(int32_t p256)                  /* p256 = MIDI note * 256 */
{
    p256 = clampi(p256, 0, 127 * 256);
    uint32_t u = (uint32_t)p256 >> 4, lo = (uint32_t)p256 & 15;   /* 1/16 semitone, remainder */
    uint32_t oct = u / 192, fr = u % 192;
    uint32_t a = EVO_PITCH[fr], b = EVO_PITCH[fr + 1];
    return (a + (((b - a) * lo) >> 4)) << oct;
}

/* ------------------------------------------------------------------ oscillators */
/* polyBLEP residual, Q15, for the sample just after (ph small) or just before (ph near 2^32) an edge */
static int32_t blep(uint32_t ph, uint32_t inc, uint32_t rinv)    /* rinv = 2^47 / inc, per block */
{
    if (ph < inc) {
        int32_t t = (int32_t)mulhi(ph, rinv);                              /* ph / inc, Q15 */
        return (2 * t - mul15(t, t)) - 32768;
    }
    if (ph > 0u - inc) {
        int32_t t = -(int32_t)mulhi(0u - ph, rinv);                        /* negative, magnitude < inc */
        return mul15(t, t) + 2 * t + 32768;
    }
    return 0;
}

static int32_t osc_analog(uint32_t ph, uint32_t inc, uint32_t rinv, int shape)
{
    if (shape >= 3) {
        uint32_t w = (uint32_t)(shape - 3) * 2u + 1u;       /* pulse width 0..99 -> 1..199 of 200 */
        uint32_t thr = w * 21474836u;                                /* 2^32 / 200 */
        uint32_t lim = inc * 2;
        if (thr < lim) thr = lim;
        if (thr > 0u - lim) thr = 0u - lim;
        int32_t v = ph < thr ? 32767 : -32768;
        return v + blep(ph, inc, rinv) - blep(ph - thr, inc, rinv);
    }
    int32_t saw = (int32_t)(ph >> 16) - 32768 - blep(ph, inc, rinv);
    if (shape == 0) return saw;
    uint32_t pp = ph >> 16, v = (pp & 0x8000u) ? (0xFFFFu - pp) : pp;
    int32_t tri = (int32_t)v * 2 - 32768;
    return shape == 1 ? tri : (saw + tri) >> 1;
}

/* inc is the oscillator's phase step: the harmonics that fit under half the sample rate decide which copy of the wave is used */
static int32_t osc_digital(uint32_t ph, uint32_t inc, int wave)
{
    const int16_t *w = inc < (1u << 25) ? EVO_WAVES[wave]            /* up to 63 harmonics: below ~690 Hz at 44.1k */
                     : inc < (1u << 26) ? EVO_WAVES_MIP[0][wave]      /* 31 */
                     : inc < (1u << 27) ? EVO_WAVES_MIP[1][wave]      /* 15 */
                     :                    EVO_WAVES_MIP[2][wave];     /* 7 */
    uint32_t i = ph >> 25, fr = (ph >> 9) & 0xFFFFu;
    int32_t a = w[i], b = w[(i + 1) & 127];
    return a + mul16(b - a, (int32_t)fr);
}

/* ------------------------------------------------------------------ filter (trapezoidal state-variable, low-pass) */
static int32_t svf(evo_svf_t *s, int32_t x, int32_t g, int32_t k20, int32_t g1)
{
    int32_t t = x - mul20(g + k20, s->s1) - s->s2;
    int32_t hp = mul20(t, g1);
    int32_t gh = mul20(g, hp);
    int32_t bp = gh + s->s1;
    s->s1 = clampi(gh + bp, -(1 << 22), 1 << 22);
    int32_t gb = mul20(g, bp);
    int32_t lp = gb + s->s2;
    s->s2 = clampi(gb + lp, -(1 << 22), 1 << 22);
    return clampi(lp, -(1 << 22), 1 << 22);
}

static int32_t svf_hp(evo_svf_t *s, int32_t x, int32_t g, int32_t k20, int32_t g1)
{
    int32_t t = x - mul20(g + k20, s->s1) - s->s2;
    int32_t hp = mul20(t, g1);
    int32_t gh = mul20(g, hp);
    int32_t bp = gh + s->s1;
    s->s1 = clampi(gh + bp, -(1 << 22), 1 << 22);
    int32_t gb = mul20(g, bp);
    int32_t lp = gb + s->s2;
    s->s2 = clampi(gb + lp, -(1 << 22), 1 << 22);
    return clampi(hp, -(1 << 22), 1 << 22);
}

static int32_t softclip(int32_t x)
{
    uint32_t a = x < 0 ? (0u - (uint32_t)x) : (uint32_t)x;
    int32_t y;
    if (a >= 131072u) y = 32767;
    else {
        uint32_t i = a >> 9, f = a & 511u;
        y = (int32_t)(EVO_TANH[i] + (((int32_t)EVO_TANH[i + 1] - EVO_TANH[i]) * (int32_t)f >> 9));
    }
    return x < 0 ? -y : y;
}

/* ------------------------------------------------------------------ envelopes */
enum { ST_IDLE, ST_ATK, ST_DEC, ST_SUS, ST_REL };

static void env_gate(evo_env_t *e, int on) { e->st = on ? ST_ATK : (e->st == ST_IDLE ? ST_IDLE : ST_REL); }

static int32_t env_tick(evo_env_t *e, int a, int d, int s, int r, int lin)
{
    int32_t full = 1 << 24, sus = (int32_t)(((uint32_t)s << 24) / 100u);
    switch (e->st) {
    case ST_ATK:
        e->lvl += (int32_t)EVO_ENV_LIN[a];
        if (e->lvl >= full) { e->lvl = full; e->st = ST_DEC; }
        break;
    case ST_DEC:
        if (lin) {
            e->lvl -= (int32_t)EVO_ENV_LIN[d];
            if (e->lvl <= sus) { e->lvl = sus; e->st = ST_SUS; }
        } else {
            e->lvl -= mul16(e->lvl - sus, (int32_t)EVO_ENV_EXP[d]);
            if (e->lvl - sus < (1 << 12)) { e->lvl = sus; e->st = ST_SUS; }
        }
        break;
    case ST_SUS: e->lvl = sus; break;
    case ST_REL:
        if (lin) e->lvl -= (int32_t)EVO_ENV_LIN[r];
        else     e->lvl -= mul16(e->lvl, (int32_t)EVO_ENV_EXP[r]);
        if (e->lvl < (1 << 12)) { e->lvl = 0; e->st = ST_IDLE; }
        break;
    default: break;
    }
    if (e->lvl < 0) e->lvl = 0;
    return e->lvl;
}

/* ------------------------------------------------------------------ keys */
static int pick(const evo_t *e)                           /* index into held[] of the note that should sound */
{
    int mode = e->patch.p[EVO_KEY_MODE] >> 1, best = 0;
    for (int i = 1; i < e->nheld; i++) {
        if (mode == 0 && e->held[i] < e->held[best]) best = i;
        if (mode == 1 && e->held[i] > e->held[best]) best = i;
        if (mode == 2) best = e->nheld - 1;
    }
    return best;
}

static const uint8_t LFO_AMT[4] = { EVO_LFO1_AMT, EVO_LFO2_AMT, EVO_LFO3_AMT, EVO_LFO4_AMT };

static void retrigger(evo_t *e)
{
    int d = e->patch.p[EVO_ENV3_DELAY];
    env_gate(&e->ef, 1);
    env_gate(&e->ea, 1);
    if (d) {
        e->e3_wait = EVO_ENV_BLK[d * 110 / 100];
        e->e3.st = ST_IDLE;
        e->e3.lvl = 0;
    } else {
        e->e3_wait = 0;
        env_gate(&e->e3, 1);
    }
}

static void settle(evo_t *e, int newkey)
{
    if (e->nheld == 0) {
        e->gate = 0;
        env_gate(&e->ef, 0); env_gate(&e->ea, 0);
        e->e3_wait = 0;
        env_gate(&e->e3, 0);
        return;
    }
    int i = pick(e);
    int changed = e->held[i] != e->note || !e->gate;
    e->legato = e->gate;
    e->note = e->held[i];
    e->vel = e->held_vel[i];
    if (!e->gate) { e->gate = 1; retrigger(e); }
    else if (changed && newkey && (e->patch.p[EVO_KEY_MODE] & 1)) retrigger(e);
}

void evo_note_on(evo_t *e, int note, int vel)
{
    if (e->patch.p[EVO_KEY_XPOSE] == 0 || e->patch.p[EVO_TRIGGER_SEL] == 1) return;
    if (e->patch.p[EVO_TRIGGER_SEL] == 3 || e->patch.p[EVO_TRIGGER_SEL] == 5)
        if (e->seq_run) evo_seq_start(e);
    note = clampi(note + (int)e->patch.p[EVO_KEY_XPOSE] - 37, 0, 127);
    for (int i = 0; i < e->nheld; i++)                     /* re-press: move to the top */
        if (e->held[i] == note) {
            evo_move(&e->held[i], &e->held[i + 1], (e->nheld - i - 1));
            evo_move(&e->held_vel[i], &e->held_vel[i + 1], (e->nheld - i - 1));
            e->nheld--;
            break;
        }
    if (e->nheld == 16) {
        evo_move(e->held, e->held + 1, (int)(15)); evo_move(e->held_vel, e->held_vel + 1, (int)(15));
        e->nheld--;
    }
    for (int i = 0; i < 4; i++)
        if (e->patch.p[LFO_AMT[i]] > 100) e->lfo_ph[i] = 0;      /* amounts over 100: key sync */
    e->held[e->nheld] = (uint8_t)note;
    e->held_vel[e->nheld] = (uint8_t)clampi(vel, 1, 127);
    e->nheld++;
    settle(e, 1);
}

void evo_note_off(evo_t *e, int note)
{
    note = clampi(note + (int)e->patch.p[EVO_KEY_XPOSE] - 37, 0, 127);
    for (int i = 0; i < e->nheld; i++)
        if (e->held[i] == note) {
            evo_move(&e->held[i], &e->held[i + 1], (e->nheld - i - 1));
            evo_move(&e->held_vel[i], &e->held_vel[i + 1], (e->nheld - i - 1));
            e->nheld--;
            settle(e, 0);
            return;
        }
}

/* ---- sequencer ---- */
static int seq_len(const evo_t *e, int lane)
{
    for (int i = 0; i < 16; i++)
        if (e->patch.seq[lane][i] == 101) return i ? i : 1;
    return 16;
}
void evo_seq_set(evo_t *e, int lane, int step, int v)
{
    if (lane < 0 || lane > 3 || step < 0 || step > 15) return;
    e->patch.seq[lane][step] = (uint8_t)clampi(v, 0, 102);
}
void evo_seq_start(evo_t *e)
{
    for (int i = 0; i < 4; i++) e->seq_pos[i] = 0;
    e->seq_ph = 0;
    e->seq_first = 1;
    e->seq_run = 1;
}
void evo_seq_stop(evo_t *e)
{
    e->seq_run = 0;
    if (e->seq_on_gate && !e->gate) { env_gate(&e->ef, 0); env_gate(&e->ea, 0); env_gate(&e->e3, 0); }
    e->seq_on_gate = 0;
}
int evo_seq_pos(const evo_t *e, int lane) { return lane >= 0 && lane < 4 ? e->seq_pos[lane] : 0; }

/* Clock divide 0..12 -> steps per beat times 6 (half note = 3) */
static const uint8_t CLK6[13] = { 3, 6, 12, 12, 12, 18, 24, 24, 24, 36, 48, 72, 144 };

/* one control block of the sequencer: advance the clock, trigger, close the gate halfway through a step */
static void seq_tick(evo_t *e)
{
    const uint8_t *p = e->patch.p;
    int mode = p[EVO_TRIGGER_SEL];
    if (!e->seq_run || mode == 2) return;
    uint32_t inc = (uint32_t)p[EVO_TEMPO] * CLK6[p[EVO_CLK_DIV]] * 8658u;
    uint32_t old = e->seq_ph;
    int start = 0;
    if (e->seq_first) { e->seq_first = 0; start = 1; }
    else {
        e->seq_ph += inc;
        if (e->seq_ph < old) {
            start = 1;
            for (int l = 0; l < 4; l++)
                if (++e->seq_pos[l] >= seq_len(e, l)) e->seq_pos[l] = 0;
        }
    }
    if (start) {
        int any = 0;
        for (int l = 0; l < 4; l++) any |= e->patch.seq[l][e->seq_pos[l]] != 102;
        if (any && ((mode != 4 && mode != 5) || e->nheld)) {
            if (!e->nheld) { retrigger(e); e->seq_on_gate = 1; }
            else retrigger(e);
        }
    } else if (e->seq_on_gate && e->seq_ph >= 0x80000000u && !e->nheld) {
        env_gate(&e->ef, 0); env_gate(&e->ea, 0); env_gate(&e->e3, 0);
        e->seq_on_gate = 0;
    }
}

void evo_ctl(evo_t *e, int which, int v)
{
    if (which >= 0 && which < 4) e->ctl[which] = (uint8_t)clampi(v, 0, 127);
}

void evo_all_off(evo_t *e) { e->nheld = 0; settle(e, 0); }
void evo_bend(evo_t *e, int v14)
{
    e->bend = (clampi(v14, 0, 16383) - 8192) * (int)e->patch.p[EVO_BEND_RANGE] * 256 / 8192;
    e->bendraw = (clampi(v14, 0, 16383) - 8192) * 4;
}

/* ------------------------------------------------------------------ render */
static int32_t glide_step(const evo_t *e, int osc, int32_t *cur, int32_t target)
{
    static const uint8_t gi[4] = { EVO_GLIDE1, EVO_GLIDE2, EVO_GLIDE3, EVO_GLIDE4 };
    int g = e->patch.p[gi[osc]];
    if (g > 100) g = (g >= 200 || !e->legato) ? 0 : g - 100;   /* 101..199 fingered, 200 off */
    if (g == 0) { *cur = target; return target; }
    int32_t st = (int32_t)EVO_GLIDE[g];
    if (*cur < target) { *cur += st; if (*cur > target) *cur = target; }
    else               { *cur -= st; if (*cur < target) *cur = target; }
    return *cur;
}

/* ---- modulation: sources, destinations ---- */
typedef struct {
    int32_t q[EVO_NPARAMS];                      /* the patch plus what modulation adds, before clamping */
    int32_t pm[4];                               /* oscillator pitch, 1/256 semitone */
    int32_t cutx, cutl, cutr, resl, resr;        /* filter cutoff (1/8 step) and resonance, all / left / right */
    int32_t lfm[4], lam[4];                      /* LFO rate and amount, for the next block */
} modacc_t;

static void mod_apply(modacc_t *a, int d, int32_t m)
{
    static const uint8_t lvl[4] = { EVO_OSC1_LEVEL, EVO_OSC2_LEVEL, EVO_OSC3_LEVEL, EVO_OSC4_LEVEL };
    static const uint8_t atk[3] = { EVO_FILT_ATK, EVO_VCA_ATK, EVO_ENV3_ATK };
    int32_t *q = a->q;
    if (!m) return;
    switch (d) {
    case 1: case 2: case 3: case 4: a->pm[d - 1] += m * 155; break;           /* 99 = 60 semitones */
    case 5: for (int i = 0; i < 4; i++) a->pm[i] += m * 155; break;
    case 6: case 7: case 8: case 9: q[lvl[d - 6]] += m; break;
    case 10: for (int i = 0; i < 4; i++) q[lvl[i]] += m; break;
    case 11: q[EVO_NOISE_VOL] += m; break;
    case 13: if (q[EVO_OSC1_SHAPE] >= 3) q[EVO_OSC1_SHAPE] += m; break;
    case 14: if (q[EVO_OSC2_SHAPE] >= 3) q[EVO_OSC2_SHAPE] += m; break;
    case 15:
        if (q[EVO_OSC1_SHAPE] >= 3) q[EVO_OSC1_SHAPE] += m;
        if (q[EVO_OSC2_SHAPE] >= 3) q[EVO_OSC2_SHAPE] += m;
        break;
    case 16: q[EVO_FM_4_3] += m; break;
    case 17: q[EVO_FM_3_4] += m; break;
    case 18: q[EVO_RING_4_3] += m; break;
    case 19: q[EVO_RING_3_4] += m; break;
    case 20: a->cutx += m * 1325 / 100; break;                                   /* 99 = the whole 164 steps */
    case 21: q[EVO_FILT_SPLIT] += m; break;
    case 22: a->resl += m; a->resr += m; break;
    case 24: q[EVO_VCA_LEVEL] += m; break;
    case 38: case 39: case 40: case 41: a->lfm[d - 38] += m * 150 / 99; break;
    case 42: for (int i = 0; i < 4; i++) a->lfm[i] += m * 150 / 99; break;
    case 43: case 44: case 45: case 46: a->lam[d - 43] += m; break;
    case 47: for (int i = 0; i < 4; i++) a->lam[i] += m; break;
    case 48: q[EVO_FILT_ENV_AMT] += m; break;
    case 49: q[EVO_VCA_ENV_AMT] += m; break;
    case 50: q[EVO_ENV3_AMT] += m; break;
    case 51: q[EVO_FILT_ENV_AMT] += m; q[EVO_VCA_ENV_AMT] += m; q[EVO_ENV3_AMT] += m; break;
    case 52: case 53: case 54: q[atk[d - 52]] += m * 110 / 99; break;
    case 55: for (int i = 0; i < 3; i++) q[atk[i]] += m * 110 / 99; break;
    case 56: case 57: case 58: q[atk[d - 56] + 1] += m * 110 / 99; break;          /* decay follows attack */
    case 59: for (int i = 0; i < 3; i++) q[atk[i] + 1] += m * 110 / 99; break;
    case 60: case 61: case 62: q[atk[d - 60] + 3] += m * 110 / 99; break;          /* release is three on */
    case 63: for (int i = 0; i < 3; i++) q[atk[i] + 3] += m * 110 / 99; break;
    case 64: a->cutl += m * 1325 / 100; break;
    case 65: a->cutr += m * 1325 / 100; break;
    case 66: a->resl += m; break;
    case 67: a->resr += m; break;
    case 68: q[EVO_DISTORTION] += m; break;
    default: break;                                                              /* not implemented yet */
    }
}

static int32_t lfo_value(int shape, uint32_t ph, int32_t sh)
{
    uint32_t x;
    switch (shape) {
    case 0: x = ((ph >> 16) + 16384u) & 0xFFFFu; return (int32_t)((x & 0x8000u ? 0xFFFFu - x : x)) * 2 - 32768;
    case 1: return 32767 - (int32_t)(ph >> 16);
    case 2: return (int32_t)(ph >> 16) - 32768;
    case 3: return ph < 0x80000000u ? 32767 : -32768;
    default: return sh;
    }
}

void evo_render(evo_t *e, int32_t *out_l, int32_t *out_r, uint32_t n)
{
    static const uint8_t fq[4] = { EVO_OSC1_FREQ, EVO_OSC2_FREQ, EVO_OSC3_FREQ, EVO_OSC4_FREQ };
    static const uint8_t fi[4] = { EVO_OSC1_FINE, EVO_OSC2_FINE, EVO_OSC3_FINE, EVO_OSC4_FINE };
    static const uint8_t lf[4] = { EVO_LFO1_FREQ, EVO_LFO2_FREQ, EVO_LFO3_FREQ, EVO_LFO4_FREQ };
    static const uint8_t ls[4] = { EVO_LFO1_SHAPE, EVO_LFO2_SHAPE, EVO_LFO3_SHAPE, EVO_LFO4_SHAPE };
    static const uint8_t ld[4] = { EVO_LFO1_DEST, EVO_LFO2_DEST, EVO_LFO3_DEST, EVO_LFO4_DEST };
    static const uint8_t slot[4][3] = { { EVO_MOD1_SRC, EVO_MOD1_AMT, EVO_MOD1_DEST }, { EVO_MOD2_SRC, EVO_MOD2_AMT, EVO_MOD2_DEST },
                                        { EVO_MOD3_SRC, EVO_MOD3_AMT, EVO_MOD3_DEST }, { EVO_MOD4_SRC, EVO_MOD4_AMT, EVO_MOD4_DEST } };
    static const uint8_t perf[5][3] = { { EVO_VEL_AMT, EVO_VEL_DEST, 19 }, { EVO_WHEEL_AMT, EVO_WHEEL_DEST, 15 },
                                        { EVO_PRESS_AMT, EVO_PRESS_DEST, 16 }, { EVO_BREATH_AMT, EVO_BREATH_DEST, 17 },
                                        { EVO_FOOT_AMT, EVO_FOOT_DEST, 18 } };
    static const int8_t sync_shift[10] = { 5, 4, 3, 2, 1, 0, -1, -2, -3, -4 };   /* 151..160: beats per cycle = 2^shift */

    for (uint32_t base = 0; base + EVO_BLK <= n; base += EVO_BLK) {
        /* ---- control rate: LFOs and sources ---- */
        const uint8_t *p0 = e->patch.p;
        modacc_t a;
        int32_t src[25], lfov[4];
        uint8_t qq[EVO_NPARAMS];
        for (int i = 0; i < EVO_NPARAMS; i++) a.q[i] = p0[i];
        for (int i = 0; i < 4; i++) { a.pm[i] = 0; a.lfm[i] = 0; a.lam[i] = 0; }
        a.cutx = a.cutl = a.cutr = a.resl = a.resr = 0;
        e->rng ^= e->rng << 13; e->rng ^= e->rng >> 17; e->rng ^= e->rng << 5;
        for (int i = 0; i < 4; i++) {                    /* slop: a slow random walk, up to about 3 cents per step of the setting */
            int32_t tgt = ((int32_t)((e->rng >> (4 + 5 * i)) & 2047u) - 1024) * (int32_t)p0[EVO_SLOP] * 8 / 1024;
            e->slop[i] += (tgt - e->slop[i]) >> 5;
        }

        for (int i = 0; i < 4; i++) {
            int32_t f = clampi((int32_t)p0[lf[i]] + e->lfo_fm[i], 0, 160);
            uint32_t inc, old = e->lfo_ph[i];
            if (f <= 150) inc = EVO_LFO_INC[f];
            else {
                int k = sync_shift[f - 151];
                uint32_t b = (uint32_t)p0[EVO_TEMPO] * 51945u;
                inc = k >= 0 ? b >> k : b << -k;
            }
            e->lfo_ph[i] += inc;
            if (e->lfo_ph[i] < old) e->lfo_sh[i] = (int32_t)(e->rng >> (16 - i)) % 65536 - 32768;
            lfov[i] = lfo_value(p0[ls[i]], e->lfo_ph[i], e->lfo_sh[i]);
        }
        src[0] = 0;
        seq_tick(e);
        for (int i = 1; i < 5; i++) {                                      /* sequencer lanes, 0..100 as 0..1 */
            int v = e->patch.seq[i - 1][e->seq_pos[i - 1]];
            src[i] = (e->seq_run && v <= 100) ? v * 327 : 0;
        }
        if (e->seq_run)
            for (int l = 0; l < 4; l++) {                                  /* lane destinations: semitones for pitch and filter */
                int v = e->patch.seq[l][e->seq_pos[l]], d = p0[EVO_SEQ1_DEST + l];
                if (v > 100 || !d) continue;
                if (d >= 1 && d <= 5) for (int i = 0; i < 4; i++) { if (d == 5 || d == i + 1) a.pm[i] += v * 256; }
                else if (d == 20) a.cutx += v * 8;
                else if (d == 64) a.cutl += v * 8;
                else if (d == 65) a.cutr += v * 8;
                else mod_apply(&a, d, v);
            }
        for (int i = 0; i < 4; i++) src[5 + i] = lfov[i];
        src[9] = e->ef.lvl >> 9; src[10] = e->ea.lvl >> 9; src[11] = e->e3.lvl >> 9;
        src[12] = 0; src[13] = 0;                                          /* external input: not yet */
        src[14] = e->bendraw;
        for (int i = 0; i < 4; i++) src[15 + i] = e->ctl[i] * 258;
        src[19] = e->vel * 258;
        src[20] = ((int32_t)e->note - 64) * 512;
        src[21] = 0;
        src[22] = (int32_t)(e->rng >> 16) - 32768;
        src[23] = clampi(e->last3, -32767, 32767);
        src[24] = clampi(e->last4, -32767, 32767);

        for (int i = 0; i < 4; i++) {                                      /* LFO routings: amount 1..100, over 100 = key sync */
            int32_t am = p0[LFO_AMT[i]];
            am = clampi((am > 100 ? am - 100 : am) + e->lfo_am[i], 0, 100);
            mod_apply(&a, p0[ld[i]], (lfov[i] * am) >> 15);
        }
        {
            int32_t vs = 100 - (int32_t)p0[EVO_ENV3_VEL] + (int32_t)p0[EVO_ENV3_VEL] * e->vel / 127;
            int32_t am = ((int32_t)p0[EVO_ENV3_AMT] - 99) * vs / 100;
            mod_apply(&a, p0[EVO_ENV3_DEST], (src[11] * am) >> 15);
        }
        for (int i = 0; i < 4; i++) {                                      /* the four slots */
            int s = p0[slot[i][0]];
            if (s && s <= 24)
                mod_apply(&a, p0[slot[i][2]], (src[s] * ((int32_t)p0[slot[i][1]] - 99)) >> 15);
        }
        for (int i = 0; i < 5; i++)                                        /* velocity, wheel, pressure, breath, foot */
            mod_apply(&a, p0[perf[i][1]], (src[perf[i][2]] * ((int32_t)p0[perf[i][0]] - 99)) >> 15);
        for (int i = 0; i < 4; i++) { e->lfo_fm[i] = a.lfm[i]; e->lfo_am[i] = a.lam[i]; }
        for (int i = 0; i < EVO_NPARAMS; i++) qq[i] = (uint8_t)clampi(a.q[i], PMIN[i], PMAX[i]);
        const uint8_t *p = qq;
        int32_t cutx = a.cutx, cutl = a.cutl, cutr = a.cutr, resl = a.resl, resr = a.resr;

        /* ---- control rate: envelopes, pitch ---- */
        int lin = p[EVO_ENV_SHAPE];
        int32_t fl = env_tick(&e->ef, p[EVO_FILT_ATK], p[EVO_FILT_DEC], p[EVO_FILT_SUS], p[EVO_FILT_REL], lin);
        int32_t al = env_tick(&e->ea, p[EVO_VCA_ATK], p[EVO_VCA_DEC], p[EVO_VCA_SUS], p[EVO_VCA_REL], lin);
        if (e->e3_wait) {
            if (--e->e3_wait == 0) env_gate(&e->e3, 1);
        } else {
            env_tick(&e->e3, p[EVO_ENV3_ATK], p[EVO_ENV3_DEC], p[EVO_ENV3_SUS], p[EVO_ENV3_REL], lin);
        }

        uint32_t inc[4], rinv[4];
        int target_note = e->note * 256;
        for (int i = 0; i < 4; i++) {
            int32_t c = glide_step(e, i, &e->cur[i], target_note);
            int32_t pitch = (int32_t)p[fq[i]] * 256 + ((int32_t)p[fi[i]] - 50) * 256 / 100 + (c - 60 * 256) + e->bend + a.pm[i] + e->slop[i];
            inc[i] = pitch_inc(pitch);
            rinv[i] = (uint32_t)evo_udiv64(1ULL << 47, inc[i] ? inc[i] : 1u);
        }

        int velf = e->vel;                                     /* 1..127 */
        int32_t fenv_amt = (int32_t)p[EVO_FILT_ENV_AMT] - 99;
        fenv_amt = fenv_amt * (100 - (int32_t)p[EVO_FILT_ENV_VEL] + (int32_t)p[EVO_FILT_ENV_VEL] * velf / 127) / 100;
        int32_t cut8 = (int32_t)p[EVO_FILT_FREQ] * 8 + cutx
                     + ((((fl * fenv_amt) >> 11) * 1312 / 99) >> 13)      /* fl * amt * 8*164/99 >> 24 */
                     + ((e->note - 60) * (int32_t)p[EVO_FILT_KEY] * 8) / 72;
        int32_t split8 = (int32_t)p[EVO_FILT_SPLIT] * 96 / 100;
        int32_t g[2], g1[2], k20[2];
        for (int c = 0; c < 2; c++) {
            int32_t cc = clampi(cut8 + (c ? split8 + cutr : -split8 + cutl), 0, 164 * 8);
            g[c] = EVO_FG[cc];
        }
        for (int c = 0; c < 2; c++) {
            int32_t rs = clampi((int32_t)p[EVO_RESONANCE] + (c ? resr : resl), 0, 100);
            int32_t k1 = (131072 - (rs * (131072 - 1311)) / 100) << 4;   /* Q20 */
            k20[c] = k1;
            g1[c] = (int32_t)evo_udiv64(1ULL << 40, (uint64_t)((1 << 20) + mul20(g[c], g[c] + k1)));
        }
        int32_t k2 = 1482910, g2[2];
        for (int c = 0; c < 2; c++) g2[c] = (int32_t)evo_udiv64(1ULL << 40, (uint64_t)((1 << 20) + mul20(g[c], g[c] + k2)));
        int poles4 = p[EVO_FILT_POLES] && e->lite < 2;

        int32_t vamt = p[EVO_VCA_ENV_AMT];
        vamt = vamt * (100 - (int32_t)p[EVO_VCA_ENV_VEL] + (int32_t)p[EVO_VCA_ENV_VEL] * velf / 127) / 100;
        int32_t vca = ((al * vamt) / 100 >> 8) + ((int32_t)p[EVO_VCA_LEVEL] << 16) / 100;  /* Q16 */
        if (vca > 65536) vca = 65536;
        int32_t gain = (vca * (int32_t)p[EVO_PROG_VOLUME]) / 100;                          /* Q16 */

        int32_t lev[4] = { p[EVO_OSC1_LEVEL], p[EVO_OSC2_LEVEL], p[EVO_OSC3_LEVEL], p[EVO_OSC4_LEVEL] };
        int sh1 = p[EVO_OSC1_SHAPE], sh2 = p[EVO_OSC2_SHAPE];
        int w3 = p[EVO_OSC3_WAVE], w4 = p[EVO_OSC4_WAVE];
        int fm43 = p[EVO_FM_4_3], fm34 = p[EVO_FM_3_4], rm43 = p[EVO_RING_4_3], rm34 = p[EVO_RING_3_4];
        int sync = p[EVO_OSC_SYNC];
        int32_t noise = p[EVO_NOISE_VOL];
        int pan = p[EVO_OUT_PAN];
        /* pan 0 stereo, 3 mono (both channels on both outputs), 6 reversed: how much of the other channel joins each output */
        int32_t cross = pan <= 3 ? (pan * 100) / 3 : ((6 - pan) * 100) / 3;
        int swap = pan > 3;

        /* ---- control rate: effects ---- */
        int hpv = p[EVO_HPF], hp_in = hpv > 100, hp_out = hpv >= 1 && hpv <= 99;
        int32_t hg = 0, hg1 = 0;
        if (hp_in || hp_out) {
            hg = EVO_FG[(47 + (hp_in ? hpv - 100 : hpv)) * 8];
            hg1 = (int32_t)evo_udiv64(1ULL << 40, (uint64_t)((1 << 20) + mul20(hg, hg + k2)));
        }
        int dv = p[EVO_DISTORTION], dist_in = dv > 100, dist_out = dv >= 1 && dv <= 99;
        int32_t dgain = 256 + ((dv > 100 ? dv - 100 : dv) * 3840) / 99;
        int hack = p[EVO_OUTPUT_HACK], hack_hold_n = 1 + hack / 2;
        int32_t fbg = (int32_t)p[EVO_FB_AMT] * 311;
        uint32_t fblen = EVO_FBLEN[p[EVO_FB_FREQ] > 48 ? 48 : p[EVO_FB_FREQ]];
        int grunge = p[EVO_GRUNGE];
        int32_t dt[3], dl[3];
        {
            static const uint8_t tp[3] = { EVO_DLY1_TIME, EVO_DLY2_TIME, EVO_DLY3_TIME };
            static const uint8_t lp[3] = { EVO_DLY1_LEVEL, EVO_DLY2_LEVEL, EVO_DLY3_LEVEL };
            for (int i = 0; i < 3; i++) {
                int32_t v = p[tp[i]], t;
                if (v <= 150) t = v * 55;
                else t = (int32_t)evo_udiv64((uint64_t)((uint32_t)(v - 150) * 330750u), p[EVO_TEMPO]);   /* 1/8 beat steps */
                dt[i] = t > 8191 ? 8191 : t;
                dl[i] = (v && p[lp[i]]) ? p[lp[i]] : 0;
            }
        }
        int32_t dfi = p[EVO_DLY_FB_IN], dff = p[EVO_DLY_FB_FILT];
        if (e->lite) { hp_in = hp_out = dist_in = dist_out = 0; hack = 0; fbg = 0; dl[0] = dl[1] = dl[2] = 0; dff = 0; }

        /* ---- audio rate ---- */
        for (uint32_t s = 0; s < EVO_BLK; s++) {
            uint32_t old2 = e->ph[1];
            e->ph[0] += inc[0]; e->ph[1] += inc[1]; e->ph[2] += inc[2]; e->ph[3] += inc[3];
            if (sync && e->ph[1] < old2) e->ph[0] = 0;

            int32_t o1 = osc_analog(e->ph[0], inc[0], rinv[0], sh1);
            int32_t o2 = osc_analog(e->ph[1], inc[1], rinv[1], sh2);
            uint32_t p3 = e->ph[2] + (uint32_t)(e->last4 * fm43) * 1024u;
            uint32_t p4 = e->ph[3] + (uint32_t)(e->last3 * fm34) * 1024u;
            int32_t o3 = osc_digital(p3, inc[2], w3 & 127);
            int32_t o4 = osc_digital(p4, inc[3], w4 & 127);
            int32_t r3 = o3 + ((mul15(o3, e->last4) - o3) * rm43) / 100;
            int32_t r4 = o4 + ((mul15(o4, e->last3) - o4) * rm34) / 100;
            e->last3 = r3; e->last4 = r4;

            e->rng ^= e->rng << 13; e->rng ^= e->rng >> 17; e->rng ^= e->rng << 5;
            int32_t nz = ((int32_t)(e->rng >> 16) - 32768) * noise / 100;

            int32_t xl = (o1 * lev[0] + r3 * lev[2]) / 100 + nz / 2;
            int32_t xr = (o2 * lev[1] + r4 * lev[3]) / 100 + nz / 2;

            if (fbg) {                                                   /* tuned feedback, back into the filter input */
                uint32_t pos = ((uint32_t)e->fbw << 8) - fblen, ix = (pos >> 8) & 4095u, fr = pos & 255u;
                int32_t a0 = e->fbl[0][ix], b0 = e->fbl[0][(ix + 1u) & 4095u];
                int32_t a1 = e->fbl[1][ix], b1 = e->fbl[1][(ix + 1u) & 4095u];
                int32_t fl_ = (a0 + (((b0 - a0) * (int32_t)fr) >> 8)), fr_ = (a1 + (((b1 - a1) * (int32_t)fr) >> 8));
                fl_ = (fl_ * fbg) >> 15;
                fr_ = (fr_ * fbg) >> 15;
                if (grunge) { fl_ = softclip(fl_ * 4) + nz / 16; fr_ = softclip(fr_ * 4) + nz / 16; }
                xl += fl_; xr += fr_;
            }
            xl += (e->dtap[0] * dff) / 100;
            xr += (e->dtap[1] * dff) / 100;
            if (hp_in) { xl = svf_hp(&e->hp[0][1], svf_hp(&e->hp[0][0], xl, hg, k2, hg1), hg, k2, hg1);
                         xr = svf_hp(&e->hp[1][1], svf_hp(&e->hp[1][0], xr, hg, k2, hg1), hg, k2, hg1); }
            if (dist_in) { xl = softclip(mul8(xl, dgain)); xr = softclip(mul8(xr, dgain)); }

            int32_t yl = svf(&e->f[0][0], xl, g[0], k20[0], g1[0]);
            int32_t yr = svf(&e->f[1][0], xr, g[1], k20[1], g1[1]);
            if (poles4) {
                yl = svf(&e->f[0][1], yl, g[0], k2, g2[0]);
                yr = svf(&e->f[1][1], yr, g[1], k2, g2[1]);
            }
            yl = mul16(yl, gain);
            yr = mul16(yr, gain);
            if (hp_out) { yl = svf_hp(&e->hp[0][1], svf_hp(&e->hp[0][0], yl, hg, k2, hg1), hg, k2, hg1);
                          yr = svf_hp(&e->hp[1][1], svf_hp(&e->hp[1][0], yr, hg, k2, hg1), hg, k2, hg1); }
            if (dist_out) { yl = softclip(mul8(yl, dgain)); yr = softclip(mul8(yr, dgain)); }
            if (hack) {                                                  /* output hack: fewer bits, held samples */
                if (e->hack_cnt == 0) {
                    int32_t m = ~((1 << hack) - 1);
                    e->hack_hold[0] = clampi(yl, -32768, 32767) & m;
                    e->hack_hold[1] = clampi(yr, -32768, 32767) & m;
                }
                if (++e->hack_cnt >= hack_hold_n) e->hack_cnt = 0;
                yl = e->hack_hold[0]; yr = e->hack_hold[1];
            }
            e->fbl[0][e->fbw] = (int16_t)clampi(yl, -32768, 32767);       /* feedback line: the output before the pan */
            e->fbl[1][e->fbw] = (int16_t)clampi(yr, -32768, 32767);
            e->fbw = (uint16_t)((e->fbw + 1u) & 4095u);

            int32_t tl = 0, tr = 0;                                      /* three delay taps */
            for (int k = 0; k < 3; k++)
                if (dl[k]) {
                    uint32_t ix = (uint32_t)(e->dw - dt[k]) & 8191u;
                    tl += (e->dly[0][ix] * dl[k]) / 100;
                    tr += (e->dly[1][ix] * dl[k]) / 100;
                }
            e->dly[0][e->dw] = (int16_t)clampi(softclip(yl + (tl * dfi) / 100), -32768, 32767);
            e->dly[1][e->dw] = (int16_t)clampi(softclip(yr + (tr * dfi) / 100), -32768, 32767);
            e->dw = (uint16_t)((e->dw + 1u) & 8191u);
            e->dtap[0] = tl; e->dtap[1] = tr;

            int32_t ml, mr;
            if (!swap) { ml = yl + yr * cross / 100; mr = yr + yl * cross / 100; }
            else       { ml = yr + yl * cross / 100; mr = yl + yr * cross / 100; }
            ml += tl; mr += tr;
            out_l[base + s] = softclip(ml);
            out_r[base + s] = softclip(mr);
        }
    }
}
