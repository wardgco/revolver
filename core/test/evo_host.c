/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the Revolver authors */
/* Host test for the Revolver core. Build: see docs/CORE.md.  Commands: test | bench | wav OUT NOTE SECS | fuzz */
#define _POSIX_C_SOURCE 199309L
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../evo_core.h"
#include "../evo_tables.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static void render(evo_t *e, int32_t *l, int32_t *r, int n) { evo_render(e, l, r, (uint32_t)n); }

/* frequency of the left channel, from rising zero crossings, with sub-sample interpolation */
static double measure(const int32_t *x, int n)
{
    double first = -1, last = -1; int cnt = 0;
    for (int i = 1; i < n; i++)
        if (x[i - 1] < 0 && x[i] >= 0) {
            double pos = i - 1 + (double)(-x[i - 1]) / (double)(x[i] - x[i - 1]);
            if (first < 0) first = pos;
            last = pos; cnt++;
        }
    return cnt < 2 ? 0 : (cnt - 1) * (double)EVO_TBL_FS / (last - first);
}

static void wav(const char *fn, const int32_t *l, const int32_t *r, int n)
{
    FILE *f = fopen(fn, "wb"); if (!f) return;
    uint32_t sz = (uint32_t)n * 4, v;
    fwrite("RIFF", 1, 4, f); v = 36 + sz; fwrite(&v, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    v = 16; fwrite(&v, 4, 1, f); uint16_t s = 1; fwrite(&s, 2, 1, f); s = 2; fwrite(&s, 2, 1, f);
    v = EVO_TBL_FS; fwrite(&v, 4, 1, f); v = EVO_TBL_FS * 4; fwrite(&v, 4, 1, f);
    s = 4; fwrite(&s, 2, 1, f); s = 16; fwrite(&s, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&sz, 4, 1, f);
    for (int i = 0; i < n; i++) { int16_t a = (int16_t)l[i], b = (int16_t)r[i]; fwrite(&a, 2, 1, f); fwrite(&b, 2, 1, f); }
    fclose(f);
}

#define N (EVO_TBL_FS)
static int32_t L[N * 6], R[N * 6];

static void test_pitch(void)
{
    static const int notes[] = { 24, 36, 48, 60, 72, 84, 96 };
    for (unsigned k = 0; k < sizeof notes / sizeof *notes; k++) {
        evo_t e; evo_init(&e);
        evo_set(&e, EVO_FILT_FREQ, 164); evo_set(&e, EVO_FILT_ENV_AMT, 99); evo_set(&e, EVO_FILT_POLES, 0);
        evo_note_on(&e, notes[k], 100);
        render(&e, L, R, N / 4);                       /* settle */
        render(&e, L, R, N);
        double want = 440.0 * pow(2.0, (notes[k] - 69) / 12.0), got = measure(L, N);
        double cents = 1200.0 * log2(got / want);
        CHECK(fabs(cents) < 3.0, "osc1 pitch note %d: want %.2f got %.2f (%.2f cents)", notes[k], want, got, cents);
        printf("pitch note %3d  %.2f Hz  error %+.3f cents\n", notes[k], want, cents);
    }
}

static void test_digital_pitch(void)
{
    evo_t e; evo_init(&e);
    evo_set(&e, EVO_OSC1_LEVEL, 0); evo_set(&e, EVO_OSC3_LEVEL, 100); evo_set(&e, EVO_OSC3_WAVE, 0);
    evo_set(&e, EVO_FILT_FREQ, 164); evo_set(&e, EVO_FILT_POLES, 0);
    evo_note_on(&e, 57, 100);
    render(&e, L, R, N / 4); render(&e, L, R, N);
    double got = measure(R + 0, N); (void)got;
    double g = measure(L, N), want = 220.0;
    CHECK(fabs(1200 * log2(g / want)) < 3.0, "osc3 sine pitch want 220 got %.2f", g);
    printf("osc3 sine A3: %.2f Hz\n", g);
}

/* the digital oscillator on a high saw: the energy that is NOT on a harmonic of the note (aliasing), in dB below the total */
static void test_alias(void)
{
    int notes[3] = { 84, 96, 105 };
    for (int k = 0; k < 3; k++) {
        evo_t e; evo_init(&e);
        evo_set(&e, EVO_OSC1_LEVEL, 0); evo_set(&e, EVO_OSC3_LEVEL, 100); evo_set(&e, EVO_OSC3_WAVE, 2);
        evo_set(&e, EVO_FILT_FREQ, 164); evo_set(&e, EVO_FILT_POLES, 0);
        evo_note_on(&e, notes[k], 100);
        render(&e, L, R, N / 4); render(&e, L, R, 8192);
        double f = 8.175798915643707 * pow(2.0, notes[k] / 12.0), tot = 0, bad = 0;
        for (int b = 1; b < 4096; b++) {                          /* DFT in 1/2-bin steps is overkill: use bins at k*fs/8192 */
            double re = 0, im = 0, fb = b * 44100.0 / 8192.0;
            for (int n = 0; n < 8192; n++) { double w = 0.5 - 0.5 * cos(2 * 3.14159265358979 * n / 8192); re += w * L[n] * cos(2 * 3.14159265358979 * b * n / 8192.0); im += w * L[n] * sin(2 * 3.14159265358979 * b * n / 8192.0); }
            double p = re * re + im * im, h = fb / f, d = fabs(h - floor(h + 0.5)) * f;   /* Hz from the nearest harmonic */
            tot += p; if (d > 60.0) bad += p;
        }
        printf("alias note %d (%.0f Hz): %.1f dB below total\n", notes[k], f, 10 * log10(bad / tot + 1e-12));
    }
}

static void test_release(void)
{
    evo_t e; evo_init(&e);
    evo_note_on(&e, 60, 100); render(&e, L, R, N / 2);
    int32_t pk = 0; for (int i = 0; i < N / 2; i++) if (abs(L[i]) > pk) pk = abs(L[i]);
    CHECK(pk > 3000, "no sound while key held (peak %d)", pk);
    evo_note_off(&e, 60); render(&e, L, R, N * 2);
    int32_t tail = 0; for (int i = N * 2 - 1024; i < N * 2; i++) if (abs(L[i]) > tail) tail = abs(L[i]);
    CHECK(tail < 8, "tail after release not silent (%d)", tail);
    printf("held peak %d, tail peak %d\n", pk, tail);
}

static void test_modes(void)
{
    evo_t e; evo_init(&e);
    evo_note_on(&e, 60, 100); evo_note_on(&e, 64, 100);
    CHECK(e.note == 60, "low priority: expected 60, got %d", e.note);
    evo_set(&e, EVO_KEY_MODE, 4); evo_all_off(&e);
    evo_note_on(&e, 60, 100); evo_note_on(&e, 64, 100);
    CHECK(e.note == 64, "last priority: expected 64, got %d", e.note);
    evo_note_off(&e, 64);
    CHECK(e.note == 60 && e.gate, "last priority release: expected 60 gated, got %d gate %d", e.note, e.gate);
    evo_note_off(&e, 60);
    CHECK(!e.gate, "gate should be off");
}


static double rms_win(const int32_t *x, int n)
{
    double a = 0;
    for (int i = 0; i < n; i++) a += (double)x[i] * x[i];
    return sqrt(a / n);
}

static void test_mod(void)
{
    /* LFO1 (triangle, about 5 Hz) -> VCA amount: the level must swing; without the LFO it must not */
    for (int on = 0; on < 2; on++) {
        evo_t e; evo_init(&e);
        evo_set(&e, EVO_FILT_FREQ, 164); evo_set(&e, EVO_VCA_LEVEL, 50); evo_set(&e, EVO_VCA_ENV_AMT, 50);
        if (on) { evo_set(&e, EVO_LFO1_FREQ, 60); evo_set(&e, EVO_LFO1_AMT, 100); evo_set(&e, EVO_LFO1_DEST, 24); }
        evo_note_on(&e, 48, 100);
        render(&e, L, R, N / 2);
        render(&e, L, R, N * 2);
        double lo = 1e9, hi = 0;
        for (int i = 0; i + 1024 <= N * 2; i += 1024) { double r = rms_win(L + i, 1024); if (r < lo) lo = r; if (r > hi) hi = r; }
        printf("tremolo lfo=%d: rms window min %.0f max %.0f\n", on, lo, hi);
        if (on) CHECK(hi > 1.8 * (lo + 1), "LFO to VCA did not swing the level (%.0f..%.0f)", lo, hi);
        else CHECK(hi < 1.2 * (lo + 1), "level moves without an LFO (%.0f..%.0f)", lo, hi);
    }
    /* Env3 -> osc 1 frequency: starts high, settles lower (decay, sustain 0) */
    {
        evo_t e; evo_init(&e);
        evo_set(&e, EVO_FILT_FREQ, 164); evo_set(&e, EVO_FILT_POLES, 0);
        evo_set(&e, EVO_ENV3_DEST, 1); evo_set(&e, EVO_ENV3_AMT, 99 + 20); evo_set(&e, EVO_ENV3_DEC, 75); evo_set(&e, EVO_ENV3_SUS, 0);
        evo_note_on(&e, 48, 100);
        render(&e, L, R, 2048);
        double early = measure(L, 2048);
        render(&e, L, R, N * 2);
        render(&e, L, R, N);
        double late = measure(L, N), want = 130.81;
        printf("env3 -> pitch: early %.1f Hz, late %.1f Hz (note %.1f)\n", early, late, want);
        CHECK(early > 1.5 * want, "Env3 did not raise the pitch at the start (%.1f)", early);
        CHECK(fabs(1200 * log2(late / want)) < 10, "pitch did not return (%.1f)", late);
    }
    /* mod slot: mod wheel -> filter frequency opens the filter */
    {
        double lvl[2];
        for (int w = 0; w < 2; w++) {
            evo_t e; evo_init(&e);
            evo_set(&e, EVO_FILT_FREQ, 40); evo_set(&e, EVO_FILT_ENV_AMT, 99);
            evo_set(&e, EVO_MOD1_SRC, 15); evo_set(&e, EVO_MOD1_AMT, 99 + 99); evo_set(&e, EVO_MOD1_DEST, 20);
            evo_ctl(&e, 0, w ? 127 : 0);
            evo_note_on(&e, 60, 100);
            render(&e, L, R, N / 2); render(&e, L, R, 4096);
            lvl[w] = rms_win(L, 4096);
        }
        printf("wheel -> filter: rms %.0f -> %.0f\n", lvl[0], lvl[1]);
        CHECK(lvl[1] > 2.0 * lvl[0], "mod wheel did not open the filter (%.0f -> %.0f)", lvl[0], lvl[1]);
    }
    /* Env3 delay: no pitch effect until the delay passes */
    {
        evo_t e; evo_init(&e);
        evo_set(&e, EVO_FILT_FREQ, 164); evo_set(&e, EVO_FILT_POLES, 0);
        evo_set(&e, EVO_ENV3_DEST, 1); evo_set(&e, EVO_ENV3_AMT, 99 + 20); evo_set(&e, EVO_ENV3_DEC, 110); evo_set(&e, EVO_ENV3_SUS, 100);
        evo_set(&e, EVO_ENV3_DELAY, 80);
        evo_note_on(&e, 48, 100);
        render(&e, L, R, 4096);
        double early = measure(L, 4096);
        CHECK(fabs(1200 * log2(early / 130.81)) < 10, "Env3 delay: pitch moved before the delay (%.1f Hz)", early);
        printf("env3 delay: pitch before delay %.1f Hz\n", early);
    }
}

static void test_seq(void)
{
    evo_t e; evo_init(&e);
    evo_set(&e, EVO_FILT_FREQ, 164); evo_set(&e, EVO_FILT_POLES, 0);
    evo_set(&e, EVO_TEMPO, 120); evo_set(&e, EVO_CLK_DIV, 6);          /* 16th notes: 8 steps a second */
    evo_set(&e, EVO_SEQ1_DEST, 1);                                      /* osc 1 pitch, semitones */
    evo_set(&e, EVO_VCA_REL, 0);
    static const int v[5] = { 0, 12, 0, 7, 101 };
    for (int i = 0; i < 5; i++) evo_seq_set(&e, 0, i, v[i]);
    evo_note_on(&e, 48, 100); evo_note_off(&e, 48);                     /* sets the base note, then silent */
    render(&e, L, R, 4096);
    evo_seq_start(&e);
    int total = N;
    render(&e, L, R, total);
    double step = 44100.0 / 8.0;
    for (int k = 0; k < 8; k++) {
        int a = (int)(k * step) + 400, b = a + 1900;
        double got = measure(L + a, b - a), want = 130.81 * pow(2.0, v[k % 4] / 12.0);
        double cents = got > 0 ? 1200 * log2(got / want) : 999;
        printf("seq step %d: %.1f Hz (want %.1f, %+.1f cents)\n", k, got, want, cents);
        CHECK(fabs(cents) < 30.0, "seq step %d pitch %.1f want %.1f", k, got, want);
    }
    /* the gate closes halfway: the second half of a step is quiet once the release (0) is done */
    int q0 = (int)(1 * step + step * 0.75), q1 = (int)(1 * step + step * 0.95);
    double quiet = rms_win(L + q0, q1 - q0), loud = rms_win(L + (int)(1 * step + 800), 1500);
    CHECK(quiet < loud * 0.2, "gate did not close: quiet %.0f loud %.0f", quiet, loud);
    printf("seq gate: loud %.0f, end of step %.0f\n", loud, quiet);
    evo_seq_stop(&e);
}

static void presets(const char *dir)
{
    for (int n = 0; n < EVO_NPRESETS; n++) {
        evo_t e; evo_init(&e);
        evo_preset(&e.patch, n);
        int secs = 5, total = secs * N;
        int seq = e.patch.p[EVO_SEQ1_DEST] != 0;
        if (seq) evo_seq_start(&e);
        int note = 48 + (n == 3 ? 12 : 0);
        int t_on[3] = { 0, N * 2 + N / 4, N * 3 + N / 2 }, notes[3] = { note, note + 7, note + 12 };
        int t_off[3] = { N * 2 - N / 4, N * 3 + N / 4, N * 4 + N / 2 };
        for (int o = 0; o < total; o += 512) {
            for (int k = 0; k < 3; k++) {
                if (!seq && o <= t_on[k] && t_on[k] < o + 512) evo_note_on(&e, notes[k], 100);
                if (!seq && o <= t_off[k] && t_off[k] < o + 512) evo_note_off(&e, notes[k]);
            }
            evo_render(&e, L + o, R + o, 512);
        }
        int pk = 0; double a = 0;
        for (int i = 0; i < total; i++) { int v = abs(L[i]) > abs(R[i]) ? abs(L[i]) : abs(R[i]); if (v > pk) pk = v; a += (double)L[i] * L[i] + (double)R[i] * R[i]; }
        printf("preset %d %-11s peak %5d (%.1f dBFS) rms %5.0f\n", n, EVO_PRESET_NAME[n], pk, 20 * log10((pk + 1) / 32768.0), sqrt(a / (2.0 * total)));
        CHECK(pk > 800, "preset %s is silent (peak %d)", EVO_PRESET_NAME[n], pk);
        CHECK(pk < 32700, "preset %s hits the limiter (peak %d)", EVO_PRESET_NAME[n], pk);
        if (dir) {
            char fn[256];
            snprintf(fn, sizeof fn, "%s/%d_%s.wav", dir, n, EVO_PRESET_NAME[n]);
            for (char *c = fn + strlen(dir) + 1; *c; c++) if (*c == ' ') *c = '_';
            wav(fn, L, R, total);
        }
    }
}

static int distinct(const int32_t *x, int n)
{
    static unsigned char seen[65536];
    int c = 0;
    memset(seen, 0, sizeof seen);
    for (int i = 0; i < n; i++) { unsigned k = (unsigned)(x[i] + 32768) & 65535u; if (!seen[k]) { seen[k] = 1; c++; } }
    return c;
}

static void test_fx(void)
{
    /* delay: a short burst, an echo 20*55 = 1100 samples later, none without the delay */
    for (int on = 0; on < 2; on++) {
        static evo_t e; evo_init(&e);
        evo_set(&e, EVO_FILT_FREQ, 164); evo_set(&e, EVO_VCA_REL, 0); evo_set(&e, EVO_VCA_DEC, 0); evo_set(&e, EVO_VCA_SUS, 0);
        if (on) { evo_set(&e, EVO_DLY1_TIME, 20); evo_set(&e, EVO_DLY1_LEVEL, 100); }
        evo_note_on(&e, 48, 100);
        render(&e, L, R, 256);
        evo_note_off(&e, 48);
        render(&e, L + 256, R + 256, 4096 - 256);
        double before = rms_win(L + 700, 300), echo = rms_win(L + 1100, 200);
        printf("delay on=%d: before %.0f, echo window %.0f\n", on, before, echo);
        if (on) CHECK(echo > 20 * (before + 1), "no echo (%.0f vs %.0f)", echo, before);
        else CHECK(echo < 5, "echo without the delay (%.0f)", echo);
    }
    /* the CPU safety switch bypasses the delay */
    {
        static evo_t e; evo_init(&e);
        evo_set(&e, EVO_FILT_FREQ, 164); evo_set(&e, EVO_VCA_REL, 0); evo_set(&e, EVO_VCA_DEC, 0); evo_set(&e, EVO_VCA_SUS, 0);
        evo_set(&e, EVO_DLY1_TIME, 20); evo_set(&e, EVO_DLY1_LEVEL, 100);
        e.lite = 1;
        evo_note_on(&e, 48, 100);
        render(&e, L, R, 256);
        evo_note_off(&e, 48);
        render(&e, L + 256, R + 256, 4096 - 256);
        double echo = rms_win(L + 1100, 200);
        CHECK(echo < 5, "lite mode still echoes (%.0f)", echo);
    }
    /* feedback tuned to C2 (65.4 Hz): after the oscillator is muted the loop keeps ringing, period about 674 samples */
    {
        static evo_t e; evo_init(&e);
        evo_set(&e, EVO_FILT_FREQ, 164);
        evo_set(&e, EVO_FB_FREQ, 24); evo_set(&e, EVO_FB_AMT, 90);
        evo_note_on(&e, 48, 100);
        render(&e, L, R, 512);
        evo_set(&e, EVO_OSC1_LEVEL, 0);
        render(&e, L + 512, R + 512, 16384 - 512);
        double ring = rms_win(L + 8000, 4000);
        int best = 0; double bc = -1e30;
        for (int lag = 300; lag < 1500; lag++) {
            double c = 0;
            for (int i = 6000; i < 10000; i++) c += (double)L[i] * L[i + lag];
            if (c > bc) { bc = c; best = lag; }
        }
        printf("feedback: ring rms %.0f, autocorrelation peak at lag %d (want 674)\n", ring, best);
        CHECK(ring > 100, "feedback does not ring (%.0f)", ring);
        CHECK(abs(best - 674) < 4 || abs(best - 1348) < 6, "feedback tuning: lag %d", best);
    }
    /* high-pass: 100 Hz sine through HPF 70 (about 1.1 kHz) must lose most of its level */
    {
        double r[2];
        for (int h = 0; h < 2; h++) {
            static evo_t e; evo_init(&e);
            evo_set(&e, EVO_OSC1_LEVEL, 0); evo_set(&e, EVO_OSC3_LEVEL, 80); evo_set(&e, EVO_OSC3_WAVE, 0);
            evo_set(&e, EVO_FILT_FREQ, 164);
            if (h) evo_set(&e, EVO_HPF, 70);
            evo_note_on(&e, 43, 100);
            render(&e, L, R, 8192);
            r[h] = rms_win(L + 4096, 4096);
        }
        printf("hpf: rms %.0f -> %.0f\n", r[0], r[1]);
        CHECK(r[1] < 0.2 * r[0], "HPF barely attenuates a 100 Hz tone (%.0f -> %.0f)", r[0], r[1]);
    }
    /* distortion squares a sine up (crest factor falls), hack leaves few distinct values */
    {
        double crest[2];
        for (int d = 0; d < 2; d++) {
            static evo_t e; evo_init(&e);
            evo_set(&e, EVO_OSC1_LEVEL, 0); evo_set(&e, EVO_OSC3_LEVEL, 40); evo_set(&e, EVO_OSC3_WAVE, 0);
            evo_set(&e, EVO_FILT_FREQ, 164);
            if (d) evo_set(&e, EVO_DISTORTION, 90);
            evo_note_on(&e, 52, 100);
            render(&e, L, R, 8192);
            int pk = 0; for (int i = 4096; i < 8192; i++) if (abs(L[i]) > pk) pk = abs(L[i]);
            crest[d] = pk / rms_win(L + 4096, 4096);
        }
        printf("distortion: crest factor %.2f -> %.2f\n", crest[0], crest[1]);
        CHECK(crest[1] < crest[0] * 0.85, "distortion does not flatten the peaks (%.2f -> %.2f)", crest[0], crest[1]);
        static evo_t e; evo_init(&e);
        evo_set(&e, EVO_OUTPUT_HACK, 12);
        evo_note_on(&e, 52, 100);
        render(&e, L, R, 8192);
        int dc = distinct(L + 2048, 4096);
        printf("hack 12: %d distinct output values\n", dc);
        CHECK(dc < 40, "output hack leaves %d values", dc);
    }
}

static unsigned rnd(unsigned *s) { *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5; return *s; }

static void fuzz(int cases)
{
    unsigned seed = 2463534242u; int32_t mx = 0;
    for (int c = 0; c < cases; c++) {
        static evo_t e; evo_init(&e);
        for (int i = 0; i < 128; i++) {
            unsigned m = rnd(&seed) % 4;                     /* a quarter of values extreme */
            int lo = 0, hi = 255; (void)lo; (void)hi;
            evo_set(&e, i, m == 0 ? 0 : m == 1 ? 255 : (int)(rnd(&seed) % 256));
        }
        for (int l = 0; l < 4; l++)
            for (int st = 0; st < 16; st++) evo_seq_set(&e, l, st, (int)(rnd(&seed) % 120));
        if (rnd(&seed) % 2) evo_seq_start(&e);
        evo_note_on(&e, (int)(rnd(&seed) % 128), 1 + (int)(rnd(&seed) % 127));
        for (int b = 0; b < 6; b++) {
            if (rnd(&seed) % 3 == 0) evo_note_on(&e, (int)(rnd(&seed) % 128), 100);
            if (rnd(&seed) % 4 == 0) evo_note_off(&e, (int)(rnd(&seed) % 128));
            if (rnd(&seed) % 5 == 0) evo_bend(&e, (int)(rnd(&seed) % 16384));
            render(&e, L, R, 512);
            for (int i = 0; i < 512; i++) {
                int32_t a = abs(L[i]), bb = abs(R[i]);
                if (a > mx) mx = a;
                if (bb > mx) mx = bb;
            }
        }
    }
    CHECK(mx <= 32767, "output exceeded 16 bits: %d", mx);
    printf("fuzz: %d random patches, peak %d\n", cases, mx);
}

static void bench(void)
{
    evo_t e; evo_init(&e);
    evo_set(&e, EVO_OSC1_LEVEL, 50); evo_set(&e, EVO_OSC2_LEVEL, 50); evo_set(&e, EVO_OSC3_LEVEL, 50);
    evo_set(&e, EVO_OSC4_LEVEL, 50); evo_set(&e, EVO_FM_4_3, 30); evo_set(&e, EVO_RING_3_4, 30);
    evo_note_on(&e, 48, 100);
    struct timespec a, b; clock_gettime(CLOCK_MONOTONIC, &a);
    int reps = 200; for (int i = 0; i < reps; i++) render(&e, L, R, N);
    clock_gettime(CLOCK_MONOTONIC, &b);
    double s = (b.tv_sec - a.tv_sec) + (b.tv_nsec - a.tv_nsec) * 1e-9;
    printf("bench: %.1fx real time on this computer (4 oscillators, 4-pole)\n", reps / s);
}

int main(int argc, char **argv)
{
    const char *cmd = argc > 1 ? argv[1] : "test";
    if (!strcmp(cmd, "test")) { test_pitch(); test_digital_pitch(); test_alias(); test_release(); test_modes(); test_mod(); test_seq(); test_fx(); fuzz(300); }
    else if (!strcmp(cmd, "presets")) presets(argc > 2 ? argv[2] : NULL);
    else if (!strcmp(cmd, "fuzz")) fuzz(argc > 2 ? atoi(argv[2]) : 3000);
    else if (!strcmp(cmd, "bench")) bench();
    else if (!strcmp(cmd, "wav") && argc > 4) {
        evo_t e; evo_init(&e);
        evo_set(&e, EVO_OSC2_LEVEL, 60); evo_set(&e, EVO_OSC2_FINE, 55); evo_set(&e, EVO_OSC3_LEVEL, 40);
        evo_set(&e, EVO_OSC3_WAVE, 3); evo_set(&e, EVO_FILT_FREQ, 70); evo_set(&e, EVO_RESONANCE, 40);
        evo_set(&e, EVO_FILT_SPLIT, 20); evo_set(&e, EVO_FILT_DEC, 70); evo_set(&e, EVO_FILT_SUS, 20);
        int secs = atoi(argv[4]); int total = secs * N; int hold = total * 2 / 3;
        evo_note_on(&e, atoi(argv[3]), 110);
        for (int o = 0; o < total; o += 512) {
            if (o >= hold && e.gate) evo_note_off(&e, atoi(argv[3]));
            evo_render(&e, L + o, R + o, 512);
        }
        wav(argv[2], L, R, total);
    }
    printf(fails ? "%d FAILED\n" : "all checks passed\n", fails);
    return fails != 0;
}
