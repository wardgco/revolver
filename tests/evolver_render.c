/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the Revolver authors */
/* A standalone host for the EVOLVER engine: renders audio to WAV files on a computer, so the sound can be
 * heard and measured before it goes near the FM-1. The voice envelope is the firmware's own (voice.c env_tick,
 * the same ENV_LIN / ENV_EXP tables); the voice allocator, filter envelope amount and LFO are simplified, and
 * there is no master effect chain: what you hear is the engine, dry.
 *
 *   python3 tools/gen_tables.py build/tables.h
 *   cc -O2 -std=c99 -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -Ibuild -o build/evolver_render \
 *      tests/evolver_render.c
 *
 *   evolver_render phrases OUTDIR          one short phrase per preset: OUTDIR/NN_NAME.wav
 *   evolver_render tone OUT.wav NOTE SECS E0 E1 E2 E3 E4 E5 E6 E7 [FENV]   one held note, to measure
 *   evolver_render sweep                   every parameter at its extremes: peak and stability
 *   evolver_render bench                   host time per voice-block: EVOLVER against ANALOG and TRIO (relative only) */
#define _POSIX_C_SOURCE 199309L                         /* clock_gettime under -std=c99 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define NVOICE 8
#define NPART 4
#include "tables.h"
#include "../firmware/engines/src/felucca_engine.h"

enum { P_ATK, P_DEC, P_SUS, P_REL, P_FTYPE, P_E0, P_E1, P_E2, P_E3, P_E4, P_E5, P_E6, P_E7, P_COUNT };
typedef struct track {
    int16_t p[P_COUNT];
    voice_t v[NVOICE];
} track_t;
static track_t trk[NPART];

#include "../firmware/engines/src/dsp.c"
#include "../firmware/engines/src/eng_analog.c"
#include "../firmware/engines/src/eng_trio.c"
#include "../firmware/src/eng_evolver.c"

/* ------------------------------------------------------------ voices --- */
static uint32_t vage;

static void voice_on(track_t *t, const engine_t *e, voice_t *v, uint32_t note, int32_t fine)
{
    int sounding = v->active && v->stage != 0;
    uint32_t ph0 = v->ph[0], ph1 = v->ph[1], ph2 = v->ph[2], k;
    int32_t s[8];
    memcpy(s, v->s, sizeof s);
    v->note = (uint8_t)note;
    v->vel = 100;
    v->gate = 1;
    v->active = 1;
    v->stage = 1;
    v->age = ++vage;
    v->pitch16 = v->pitch_cur = (int32_t)note * 16;
    v->fine = fine;
    if (!sounding)
        v->env = v->env_out = 0;
    e->note_on(t, v);
    if (sounding) {                                     /* a retrigger keeps the phases and the keep slots */
        v->ph[0] = ph0;
        v->ph[1] = ph1;
        v->ph[2] = ph2;
        for (k = 0; k < 8u; k++)
            if (k != 2u && k != 3u && (e->keep >> k & 1u))
                v->s[k] = s[k];
    }
}

static void voice_off(voice_t *v)
{
    if (v->active) {
        v->gate = 0;
        v->stage = 3;
    }
}

/* voice.c env_tick, once per block */
static int32_t env_tick(track_t *t, voice_t *v)
{
    const int16_t *p = t->p;
    int32_t sus = (int32_t)p[P_SUS] << 17;
    switch (v->stage) {
    case 1:
        v->env += (int32_t)ENV_LIN[p[P_ATK] & 127];
        if (v->env >= (1 << 24)) {
            v->env = 1 << 24;
            v->stage = 2;
        }
        break;
    case 2:
        v->env += mulq16(sus - v->env, ENV_EXP[p[P_DEC] & 127]);
        break;
    case 3:
        v->env -= mulq16(v->env, ENV_EXP[p[P_REL] & 127]);
        if (v->env < (1 << 12)) {
            v->env = 0;
            v->stage = 0;
            v->active = 0;
        }
        break;
    default:
        v->env = 0;
        break;
    }
    return v->env >> 9;                                 /* Q15 */
}

/* ------------------------------------------------------------ the part --- */
typedef struct {
    int32_t *pcm;                                       /* the whole render, one int32 per sample */
    uint32_t n, cap;
    int32_t peak;
} capture_t;

static void cap_init(capture_t *c, uint32_t cap)
{
    c->pcm = calloc(cap, sizeof *c->pcm);
    c->n = 0;
    c->cap = cap;
    c->peak = 0;
}

static int fenv_amount;                                 /* ENV -> FILTER, -64..63 (the preset's fenv) */
static int shape_lfo;                                   /* 1: a slow triangle on the shape (PWM) */

/* one block of the part: every active voice through the engine into out[CTL] */
static void render_block(track_t *t, const engine_t *e, int32_t *last, uint32_t blk, int32_t *out)
{
    uint32_t k;
    memset(out, 0, CTL * sizeof *out);
    if (e->block)
        e->block(t);
    for (k = 0; k < NVOICE; k++) {
        voice_t *v = &t->v[k];
        vmod_t m;
        int32_t a;
        uint32_t base;
        if (!v->active)
            continue;
        a = env_tick(t, v);
        if (!v->active)
            continue;
        base = pitch_inc((uint32_t)clamp(v->pitch16, 0, 2047));
        memset(&m, 0, sizeof m);
        m.pitch16 = v->pitch16;
        m.inc = base + (uint32_t)((int32_t)(base >> 12) * v->fine);
        m.fine = v->fine;
        m.amp0 = last[k];
        m.amp1 = a;
        m.envq15 = a;
        m.cutoff = (a * fenv_amount) >> 7;
        {
            int32_t ph = (int32_t)((blk * 24u) % 2048u), tri = ph < 1024 ? ph : 2048 - ph;   /* ~0.9 Hz */
            m.shape = (64 << 8) + (shape_lfo ? (tri - 512) * 40 : 0);
        }
        last[k] = a;
        e->render(t, v, out, CTL, &m);
    }
}

static void cap_block(capture_t *c, const int32_t *out)
{
    uint32_t i;
    for (i = 0; i < CTL && c->n < c->cap; i++) {
        int32_t a = out[i] < 0 ? -out[i] : out[i];
        c->pcm[c->n++] = out[i];
        if (a > c->peak)
            c->peak = a;
    }
}

static void load_preset(track_t *t, const preset_t *pr)
{
    uint32_t k;
    memset(t, 0, sizeof *t);
    for (k = 0; k < 8u; k++)
        t->p[P_E0 + k] = pr->e[k];
    t->p[P_ATK] = pr->env[0];
    t->p[P_DEC] = pr->env[1];
    t->p[P_SUS] = pr->env[2];
    t->p[P_REL] = pr->env[3];
    fenv_amount = pr->fenv;
}

/* ------------------------------------------------------------ WAV out --- */
static void put32(FILE *f, uint32_t v) { fputc(v, f); fputc(v >> 8, f); fputc(v >> 16, f); fputc(v >> 24, f); }
static void put16(FILE *f, uint32_t v) { fputc(v, f); fputc(v >> 8, f); }

static int write_wav(const char *path, const int32_t *pcm, uint32_t n)
{
    FILE *f = fopen(path, "wb");
    uint32_t i;
    if (!f)
        return -1;
    fwrite("RIFF", 1, 4, f); put32(f, 36 + n * 2); fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16); put16(f, 1); put16(f, 1); put32(f, FS); put32(f, FS * 2); put16(f, 2); put16(f, 16);
    fwrite("data", 1, 4, f); put32(f, n * 2);
    for (i = 0; i < n; i++)
        put16(f, (uint32_t)(int16_t)clamp(pcm[i], -32768, 32767));
    fclose(f);
    return 0;
}

/* ------------------------------------------------------------ phrases --- */
static const uint8_t ARP[8] = {0, 3, 7, 12, 10, 7, 3, 0};

static int cmd_phrases(const char *dir)
{
    uint32_t j;
    char path[512];
    for (j = 0; j < ENG_EVOLVER.npresets; j++) {
        const preset_t *pr = &ENG_EVOLVER.presets[j];
        track_t *t = &trk[0];
        capture_t c;
        int32_t last[NVOICE] = {0}, out[CTL];
        uint32_t root = pr->mono && pr->e[0] == EV_SUB ? 36 : pr->mono ? 48 : 55;
        uint32_t step_blocks = FS / 4 / CTL, nblk = step_blocks * 8 + step_blocks * 3 + FS / CTL, b, vi = 0;
        load_preset(t, pr);
        shape_lfo = pr->e[0] == EV_PLS;
        memset(trk, 0, sizeof trk[1]);
        load_preset(t, pr);
        vage = 0;
        cap_init(&c, nblk * CTL);
        for (b = 0; b < nblk; b++) {
            uint32_t step = b / step_blocks, within = b % step_blocks, k;
            if (step < 8) {                             /* eight eighth notes (120 BPM), gate 70 % */
                if (within == 0) {
                    voice_t *v = pr->mono ? &t->v[0] : &t->v[vi++ % 4u];
                    voice_on(t, &ENG_EVOLVER, v, root + ARP[step], 0);
                }
                if (within == step_blocks * 7 / 10)
                    for (k = 0; k < NVOICE; k++)
                        voice_off(&t->v[k]);
            } else if (step == 8 && within == 0) {      /* a chord, held */
                voice_on(t, &ENG_EVOLVER, &t->v[0], root, 0);
                voice_on(t, &ENG_EVOLVER, &t->v[1], root + 7, 3);
                voice_on(t, &ENG_EVOLVER, &t->v[2], root + 12 + 4, -3);
            } else if (step == 10 && within == 0) {
                for (k = 0; k < NVOICE; k++)
                    voice_off(&t->v[k]);
            }
            render_block(t, &ENG_EVOLVER, last, b, out);
            cap_block(&c, out);
        }
        snprintf(path, sizeof path, "%s/%02u_%s.wav", dir, j + 1, pr->name);
        for (char *s = path + strlen(dir) + 1; *s; s++)
            if (*s == ' ')
                *s = '_';
        {   /* the raw sum of the chord's voices goes past 16 bit (the firmware's master stage brings it down): for
             * listening, each file is scaled to a 70 % peak, so loudness differences between presets are not kept */
            uint32_t q;
            for (q = 0; q < c.n && c.peak > 0; q++)
                c.pcm[q] = (int32_t)((int64_t)c.pcm[q] * 22938 / c.peak);
        }
        if (write_wav(path, c.pcm, c.n)) {
            fprintf(stderr, "cannot write %s\n", path);
            return 1;
        }
        printf("%-12s raw peak %6d, written at a 70%% peak  %s\n", pr->name, c.peak, path);
        free(c.pcm);
    }
    return 0;
}

/* ------------------------------------------------------------ one tone --- */
static int cmd_tone(int argc, char **argv)
{
    track_t *t = &trk[0];
    capture_t c;
    int32_t last[NVOICE] = {0}, out[CTL];
    uint32_t note = (uint32_t)atoi(argv[3]), nblk = (uint32_t)(atof(argv[4]) * FS / CTL), b, k;
    memset(trk, 0, sizeof trk);
    for (k = 0; k < 8u; k++)
        t->p[P_E0 + k] = (int16_t)atoi(argv[5 + k]);
    t->p[P_ATK] = 0;
    t->p[P_DEC] = 60;
    t->p[P_SUS] = 48;                                   /* about 40 % of full: the WAV does not clip */
    t->p[P_REL] = 60;
    fenv_amount = argc > 13 ? atoi(argv[13]) : 0;
    shape_lfo = 0;
    cap_init(&c, nblk * CTL);
    voice_on(t, &ENG_EVOLVER, &t->v[0], note, 0);
    for (b = 0; b < nblk; b++) {
        render_block(t, &ENG_EVOLVER, last, b, out);
        cap_block(&c, out);
    }
    write_wav(argv[2], c.pcm, c.n);
    printf("peak %d\n", c.peak);
    free(c.pcm);
    return 0;
}

/* ------------------------------------------------------------ sweep --- */
/* every parameter at its minimum, default and maximum, in combinations, at several notes, with a loud resonance
 * and the filter open: the output must stay bounded and the filter must not blow up */
static int cmd_sweep(void)
{
    static const int8_t cut_res[][2] = {{127, 127}, {0, 127}, {64, 0}, {90, 30}};
    int worst = 0, bad = 0;
    uint32_t cases = 0, loud = 0, w, d, x, r, mx, dt, cr;
    static const int notes[] = {12, 36, 60, 84, 108, 127};
    uint32_t ni;
    for (w = 0; w < EV_NSETS; w++)
        for (d = 0; d < EW_N; d++)
            for (x = 0; x < 5; x++)
                for (r = 0; r < 3; r++)
                    for (mx = 0; mx < 3; mx++)
                        for (dt = 0; dt < 2; dt++)
                            for (cr = 0; cr < 4; cr++)
                                for (ni = 0; ni < sizeof notes / sizeof *notes; ni++) {
                                    static const int8_t xs[5] = {-64, -20, 0, 20, 63}, rs[3] = {-24, 0, 24};
                                    static const int8_t ms[3] = {0, 64, 127};
                                    track_t *t = &trk[1];
                                    int32_t last[NVOICE] = {0}, out[CTL];
                                    uint32_t b;
                                    int pk = 0;
                                    memset(t, 0, sizeof *t);
                                    t->p[P_E0] = (int16_t)w;
                                    t->p[P_E1] = (int16_t)d;
                                    t->p[P_E2] = xs[x];
                                    t->p[P_E3] = rs[r];
                                    t->p[P_E4] = ms[mx];
                                    t->p[P_E5] = dt ? 50 : 0;
                                    t->p[P_E6] = cut_res[cr][0];
                                    t->p[P_E7] = cut_res[cr][1];
                                    t->p[P_SUS] = 127;
                                    t->p[P_DEC] = 60;
                                    fenv_amount = 63;
                                    shape_lfo = 1;
                                    voice_on(t, &ENG_EVOLVER, &t->v[0], (uint32_t)notes[ni], 0);
                                    voice_on(t, &ENG_EVOLVER, &t->v[1], (uint32_t)notes[ni] + 7, 20);
                                    for (b = 0; b < 40; b++) {
                                        uint32_t i;
                                        render_block(t, &ENG_EVOLVER, last, b, out);
                                        for (i = 0; i < CTL; i++) {
                                            int a = out[i] < 0 ? -out[i] : out[i];
                                            if (a > pk)
                                                pk = a;
                                        }
                                    }
                                    cases++;
                                    if (pk > worst)
                                        worst = pk;
                                    /* the design ceiling of a voice: the soft knee leaves y <= 16000 + 16383, the
                                     * voice path doubles it twice and scales by VOICE_FS: 94866, as ANALOG's */
                                    if (pk > 2 * 94866 + 64) {
                                        if (bad++ < 10)
                                            printf("OVER CEILING: wave %u digi %u xmod %d ratio %d mix %d dtn %d cut %d res %d note %d: peak %d\n",
                                                   w, d, xs[x], rs[r], ms[mx], dt ? 50 : 0, cut_res[cr][0],
                                                   cut_res[cr][1], notes[ni], pk);
                                    }
                                    if (pk > 60000)
                                        loud++;
                                }
    printf("sweep: %u cases, worst two-voice peak %d (ceiling %d), cases over 60000: %u (extreme resonance), over the ceiling: %d\n",
           cases, worst, 2 * 94866, loud, bad);
    return bad ? 1 : 0;
}

/* ------------------------------------------------------------ bench --- */
static double bench_one(const engine_t *e, const preset_t *pr)
{
    track_t *t = &trk[2];
    int32_t last[NVOICE] = {0}, out[CTL];
    uint32_t b, k, reps = 20000;
    struct timespec t0, t1;
    memset(t, 0, sizeof *t);
    for (k = 0; k < 8u; k++)
        t->p[P_E0 + k] = pr->e[k];
    t->p[P_SUS] = 127;
    t->p[P_DEC] = 60;
    fenv_amount = 0;
    shape_lfo = 0;
    for (k = 0; k < 4u; k++)
        voice_on(t, e, &t->v[k], 48 + 4 * k, (int32_t)k * 5);
    for (b = 0; b < 200; b++)
        render_block(t, e, last, b, out);
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (b = 0; b < reps; b++)
        render_block(t, e, last, b, out);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    return ((t1.tv_sec - t0.tv_sec) * 1e9 + (t1.tv_nsec - t0.tv_nsec)) / reps / 4.0;   /* ns per voice-block */
}

static int cmd_bench(void)
{
    double a = bench_one(&ENG_ANALOG, &ENG_ANALOG.presets[0]);
    double tr = bench_one(&ENG_TRIO, &ENG_TRIO.presets[0]);
    printf("host ns per voice-block (32 samples), 4 voices, optimised:\n");
    printf("  ANALOG   %7.0f   (1.00)\n", a);
    printf("  TRIO     %7.0f   (%.2f)\n", tr, tr / a);
    {
        uint32_t j;
        for (j = 0; j < ENG_EVOLVER.npresets; j++) {
            double e = bench_one(&ENG_EVOLVER, &ENG_EVOLVER.presets[j]);
            printf("  EVO %-10s %7.0f   (%.2f)\n", ENG_EVOLVER.presets[j].name, e, e / a);
        }
    }
    return 0;
}

/* ------------------------------------------------------------ level --- */
/* one voice, note 60, held: peak and RMS after the attack, for the stock engines' first presets and every EVOLVER
 * preset, so the level can be matched (the host mixes voices; one voice should sit near the others') */
static void level_one(const char *label, const engine_t *e, const preset_t *pr)
{
    track_t *t = &trk[3];
    int32_t last[NVOICE] = {0}, out[CTL];
    uint32_t b, i, k, n = 0;
    double sq = 0;
    int pk = 0;
    memset(t, 0, sizeof *t);
    for (k = 0; k < 8u; k++)
        t->p[P_E0 + k] = pr->e[k];
    t->p[P_ATK] = 0;
    t->p[P_DEC] = 60;
    t->p[P_SUS] = 100;
    t->p[P_REL] = 60;
    fenv_amount = 0;                                    /* the filter envelope aside: the level of the oscillators */
    shape_lfo = 0;
    voice_on(t, e, &t->v[0], 60, 0);
    for (b = 0; b < 600; b++) {
        render_block(t, e, last, b, out);
        if (b < 300)
            continue;
        for (i = 0; i < CTL; i++) {
            int a = out[i] < 0 ? -out[i] : out[i];
            if (a > pk)
                pk = a;
            sq += (double)out[i] * out[i];
            n++;
        }
    }
    printf("  %-18s peak %6d   rms %6.0f\n", label, pk, __builtin_sqrt(sq / n));
}

static int cmd_level(void)
{
    uint32_t j, k;
    char label[64];
    printf("one voice, note 60, sustained (stock engines for reference):\n");
    for (k = 0; k < 4; k++) {
        snprintf(label, sizeof label, "ANALOG %s", ENG_ANALOG.presets[k].name);
        level_one(label, &ENG_ANALOG, &ENG_ANALOG.presets[k]);
    }
    for (k = 0; k < 3; k++) {
        snprintf(label, sizeof label, "TRIO %s", ENG_TRIO.presets[k].name);
        level_one(label, &ENG_TRIO, &ENG_TRIO.presets[k]);
    }
    for (j = 0; j < ENG_EVOLVER.npresets; j++) {
        snprintf(label, sizeof label, "EVO %s", ENG_EVOLVER.presets[j].name);
        level_one(label, &ENG_EVOLVER, &ENG_EVOLVER.presets[j]);
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc >= 2 && !strcmp(argv[1], "level"))
        return cmd_level();
    if (argc >= 3 && !strcmp(argv[1], "phrases"))
        return cmd_phrases(argv[2]);
    if (argc >= 13 && !strcmp(argv[1], "tone"))
        return cmd_tone(argc, argv);
    if (argc >= 2 && !strcmp(argv[1], "sweep"))
        return cmd_sweep();
    if (argc >= 2 && !strcmp(argv[1], "bench"))
        return cmd_bench();
    fprintf(stderr, "usage: evolver_render phrases DIR | tone OUT.wav NOTE SECS E0..E7 [FENV] | sweep | bench\n");
    return 2;
}
