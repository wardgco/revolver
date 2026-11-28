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
        int32_t t = (int32_t)(((uint64_t)ph * rinv) >> 32);            /* ph / inc, Q15 */
        return (2 * t - (int32_t)(((int64_t)t * t) >> 15)) - 32768;
    }
    if (ph > 0u - inc) {
        int32_t t = -(int32_t)(((uint64_t)(0u - ph) * rinv) >> 32);    /* negative, magnitude < inc */
        return (int32_t)(((int64_t)t * t) >> 15) + 2 * t + 32768;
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

static int32_t osc_digital(uint32_t ph, int wave)
{
    const int16_t *w = EVO_WAVES[wave];
    uint32_t i = ph >> 25, fr = (ph >> 9) & 0xFFFFu;
    int32_t a = w[i], b = w[(i + 1) & 127];
    return a + (int32_t)(((int64_t)(b - a) * fr) >> 16);
}

/* ------------------------------------------------------------------ filter (trapezoidal state-variable, low-pass) */
static int64_t clamp64(int64_t v, int64_t lim) { return v > lim ? lim : (v < -lim ? -lim : v); }

static int32_t svf(evo_svf_t *s, int32_t x, int64_t g, int64_t k20, int64_t g1)
{
    int64_t t = (int64_t)x - (((g + k20) * s->s1) >> 20) - s->s2;
    int64_t hp = (t * g1) >> 20;
    int64_t gh = (g * hp) >> 20;
    int64_t bp = gh + s->s1;
    s->s1 = clamp64(gh + bp, 1 << 22);
    int64_t gb = (g * bp) >> 20;
    int64_t lp = gb + s->s2;
    s->s2 = clamp64(gb + lp, 1 << 22);
    return (int32_t)clamp64(lp, 1 << 22);
}

static int32_t softclip(int32_t x)
{
    uint32_t a = x < 0 ? (uint32_t)(-(int64_t)x) : (uint32_t)x;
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
            e->lvl -= (int32_t)(((int64_t)(e->lvl - sus) * EVO_ENV_EXP[d]) >> 16);
            if (e->lvl - sus < (1 << 12)) { e->lvl = sus; e->st = ST_SUS; }
        }
        break;
    case ST_SUS: e->lvl = sus; break;
    case ST_REL:
        if (lin) e->lvl -= (int32_t)EVO_ENV_LIN[r];
        else     e->lvl -= (int32_t)(((int64_t)e->lvl * EVO_ENV_EXP[r]) >> 16);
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

static void retrigger(evo_t *e) { env_gate(&e->ef, 1); env_gate(&e->ea, 1); }

static void settle(evo_t *e, int newkey)
{
    if (e->nheld == 0) {
        e->gate = 0;
        env_gate(&e->ef, 0); env_gate(&e->ea, 0);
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
    if (e->patch.p[EVO_KEY_XPOSE] == 0) return;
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

void evo_all_off(evo_t *e) { e->nheld = 0; settle(e, 0); }
void evo_bend(evo_t *e, int v14)
{
    e->bend = (clampi(v14, 0, 16383) - 8192) * (int)e->patch.p[EVO_BEND_RANGE] * 256 / 8192;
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

void evo_render(evo_t *e, int32_t *out_l, int32_t *out_r, uint32_t n)
{
    const uint8_t *p = e->patch.p;
    static const uint8_t fq[4] = { EVO_OSC1_FREQ, EVO_OSC2_FREQ, EVO_OSC3_FREQ, EVO_OSC4_FREQ };
    static const uint8_t fi[4] = { EVO_OSC1_FINE, EVO_OSC2_FINE, EVO_OSC3_FINE, EVO_OSC4_FINE };

    for (uint32_t base = 0; base + EVO_BLK <= n; base += EVO_BLK) {
        /* ---- control rate ---- */
        int lin = p[EVO_ENV_SHAPE];
        int32_t fl = env_tick(&e->ef, p[EVO_FILT_ATK], p[EVO_FILT_DEC], p[EVO_FILT_SUS], p[EVO_FILT_REL], lin);
        int32_t al = env_tick(&e->ea, p[EVO_VCA_ATK], p[EVO_VCA_DEC], p[EVO_VCA_SUS], p[EVO_VCA_REL], lin);

        uint32_t inc[4], rinv[4];
        int target_note = e->note * 256;
        for (int i = 0; i < 4; i++) {
            int32_t c = glide_step(e, i, &e->cur[i], target_note);
            int32_t pitch = (int32_t)p[fq[i]] * 256 + ((int32_t)p[fi[i]] - 50) * 256 / 100 + (c - 60 * 256) + e->bend;
            inc[i] = pitch_inc(pitch);
            rinv[i] = (uint32_t)evo_udiv64(1ULL << 47, inc[i] ? inc[i] : 1u);
        }

        int velf = e->vel;                                     /* 1..127 */
        int32_t fenv_amt = (int32_t)p[EVO_FILT_ENV_AMT] - 99;
        fenv_amt = fenv_amt * (100 - (int32_t)p[EVO_FILT_ENV_VEL] + (int32_t)p[EVO_FILT_ENV_VEL] * velf / 127) / 100;
        int32_t cut8 = (int32_t)p[EVO_FILT_FREQ] * 8
                     + ((((int32_t)(((int64_t)fl * fenv_amt) >> 11)) * 1312 / 99) >> 13)      /* fl * amt * 8*164/99 >> 24 */
                     + ((e->note - 60) * (int32_t)p[EVO_FILT_KEY] * 8) / 72;
        int32_t split8 = (int32_t)p[EVO_FILT_SPLIT] * 96 / 100;
        int64_t g[2], g1[2], k20[2];
        for (int c = 0; c < 2; c++) {
            int32_t cc = clampi(cut8 + (c ? split8 : -split8), 0, 164 * 8);
            g[c] = EVO_FG[cc];
        }
        int64_t k1 = (int64_t)(131072 - ((int32_t)p[EVO_RESONANCE] * (131072 - 1311)) / 100) << 4;   /* Q20 */
        for (int c = 0; c < 2; c++) {
            k20[c] = k1;
            g1[c] = (int64_t)evo_udiv64(1ULL << 40, (uint64_t)((1LL << 20) + ((g[c] * (g[c] + k1)) >> 20)));
        }
        int64_t k2 = 1482910, g2[2];
        for (int c = 0; c < 2; c++) g2[c] = (int64_t)evo_udiv64(1ULL << 40, (uint64_t)((1LL << 20) + ((g[c] * (g[c] + k2)) >> 20)));
        int poles4 = p[EVO_FILT_POLES];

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
        int32_t same = pan <= 3 ? 100 - (pan * 50) / 3 : 50 - ((pan - 3) * 50) / 3;  /* % of a channel that stays on its own side */
        if (pan > 3) same = 50 - ((pan - 3) * 50) / 3;                                  /* 50..0 */
        int32_t other = 100 - same;

        /* ---- audio rate ---- */
        for (uint32_t s = 0; s < EVO_BLK; s++) {
            uint32_t old2 = e->ph[1];
            e->ph[0] += inc[0]; e->ph[1] += inc[1]; e->ph[2] += inc[2]; e->ph[3] += inc[3];
            if (sync && e->ph[1] < old2) e->ph[0] = 0;

            int32_t o1 = osc_analog(e->ph[0], inc[0], rinv[0], sh1);
            int32_t o2 = osc_analog(e->ph[1], inc[1], rinv[1], sh2);
            uint32_t p3 = e->ph[2] + (uint32_t)((int64_t)e->last4 * fm43 * 1024);
            uint32_t p4 = e->ph[3] + (uint32_t)((int64_t)e->last3 * fm34 * 1024);
            int32_t o3 = osc_digital(p3, w3 & 127);
            int32_t o4 = osc_digital(p4, w4 & 127);
            int32_t r3 = o3 + ((((int32_t)((int64_t)o3 * e->last4 >> 15)) - o3) * rm43) / 100;
            int32_t r4 = o4 + ((((int32_t)((int64_t)o4 * e->last3 >> 15)) - o4) * rm34) / 100;
            e->last3 = r3; e->last4 = r4;

            e->rng ^= e->rng << 13; e->rng ^= e->rng >> 17; e->rng ^= e->rng << 5;
            int32_t nz = ((int32_t)(e->rng >> 16) - 32768) * noise / 100;

            int32_t xl = ((o1 * lev[0] + r3 * lev[2]) / 100) / 2 + nz / 2;
            int32_t xr = ((o2 * lev[1] + r4 * lev[3]) / 100) / 2 + nz / 2;

            int32_t yl = svf(&e->f[0][0], xl, g[0], k20[0], g1[0]);
            int32_t yr = svf(&e->f[1][0], xr, g[1], k20[1], g1[1]);
            if (poles4) {
                yl = svf(&e->f[0][1], yl, g[0], k2, g2[0]);
                yr = svf(&e->f[1][1], yr, g[1], k2, g2[1]);
            }
            yl = (int32_t)(((int64_t)yl * gain) >> 16);
            yr = (int32_t)(((int64_t)yr * gain) >> 16);
            int32_t ml = (yl * same + yr * other) / 100, mr = (yr * same + yl * other) / 100;
            out_l[base + s] = softclip(ml);
            out_r[base + s] = softclip(mr);
        }
    }
}
