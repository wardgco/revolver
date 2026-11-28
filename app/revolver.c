/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments; Revolver changes (C) 2026 the Revolver authors */
/* Revolver app v0: the Evolver-style core (core/) on the FM-1, derived from felucca-bsp's hwtest (boot guard,
 * screen, keys, encoders, installer entry). UNTESTED ON HARDWARE. Original hwtest comment follows.
 * felucca-bsp hardware test for the FM-1. Not a synth: it only exercises the BSP.
 *
 *   knob     MASTER pot and battery level as bars (ADC)
 *   buttons  14 buttons and 27 note keys light a cell on the screen and their own LED
 *   encoders 7 counters, one cell each (a click moves the bar; green = clockwise)
 *   screen   colour bars at the top confirm the panel and its colour order
 *   LEDs     a walk over all 41 LEDs at power-on, then each key lights its own
 *   USB      CDC serial "debug port" (115200 8N1, the rate is ignored): a status line every 250 ms
 *            and one-letter commands: h help, p print now, c last crash, x crash on purpose, w LED walk,
 *            a the keys' readings on / off, as fm1-ctl reads them (the status line then shows rows PA7 and PA8,
 *              then the top row's seven keys: 1023 open, lower the harder a key is pressed),
 *            k start the second core (experimental; each 'p' then hands it 1000 jobs: 'cpu1=' counts them), u UBOOT, r reboot
 *
 * Two boots in a row that never reach the main loop's "healthy" point drop into UBOOT, so a
 * broken build can always be replaced. The installer (tools/fm1_install.py, or a web installer) replaces hwtest over
 * USB-MIDI like any firmware. */
#include <stdint.h>
#ifndef HWTEST_EXPERIMENTAL
#define HWTEST_EXPERIMENTAL 0     /* 1: also the experimental parts (second core, a deliberate crash): hwtest-exp */
#endif
#define FELUCCA_CDC 1
#define FELUCCA_OTA 1             /* the update entry: the installer can replace hwtest over USB-MIDI */
#if HWTEST_EXPERIMENTAL                 /* the identity the installer sees, == the package's (fm1pkg.py --product) */
#define FELUCCA_ID "FM-1_1210"
#else
#define FELUCCA_ID "FM-1_990"
#endif
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
#if HWTEST_EXPERIMENTAL
#define FM1_CPU1 1                /* fm1_irq.h hands the second core's faults to fm1_cpu1.h */
#endif
#include "fm1_time.h"
#include "fm1_sys.h"
#include "fm1_irq.h"
#include "fm1_guard.h"
#if HWTEST_EXPERIMENTAL
#include "fm1_cpu1.h"
#endif
#include "fm1_timer.h"
/* the keys' readings ('a'): rows PA7 (an_v[0]) and PA8 (an_v[1]), and the top row through the probe (an_top);
 * a held key read with its row driven (as fm1-ctl does) */
static volatile uint16_t an_v[2][11], an_top[7];
#define FM1_INPUT_ANALOG(col, rowbit, v, driven) (an_v[(rowbit) - 3u][col] = (uint16_t)(v))
#define FM1_INPUT_PROBE(col, rowbit, v, pressed) (an_top[col] = (uint16_t)(v))
#define FM1_INPUT_DRIVE(col, rowbit) (FM1_KEYMAP[rowbit][col] >= 14 && ((fm1_in.notes >> (FM1_KEYMAP[rowbit][col] - 14)) & 1u))
#include "fm1_input.h"
#include "fm1_adc.h"
#include "fm1_lcd_hw.h"
#include "fm1_audio.h"
#include "fm1_flash.h"
#include "libc.c"
#include "usb.c"
#include "ota.c"

extern uint32_t _data_start[], _data_end[], _data_load[], _bss_start[], _bss_end[];
extern uint32_t _rt_start[], _rt_end[], _rt_load[];   /* code that runs from RAM: the flash driver (fm1_flash.h) */

static volatile uint32_t ms;
#if HWTEST_EXPERIMENTAL
static volatile uint32_t cpu1_count, cpu1_late;    /* jobs the second core ran ('k', then each 'p'); jobs back late */
static uint8_t cpu1_started;
static void cpu1_job(uint32_t n)                    /* runs on the second core, from the flash */
{
    cpu1_count += n;
}
#endif
#include "evo_core.c"
#include "evo_presets.c"
static uint32_t boots_ok;
/* volatile (felucca-bsp#17): a static the compiler sees only ever given the magic took it as zero at start, shrank
 * magic and pending to 1-bit flags and dropped the compare, so what the stock firmware left in RAM passed for a
 * record and the first boot after an install landed in UBOOT */
static volatile struct { uint32_t magic, pending, failed; } guard __attribute__((section(".noinit")));

void fm1_timer5_irq(void)                       /* 10 kHz: key scan, ms, USB at 2 kHz */
{
    static uint32_t sub, last, acc;
    uint32_t t = fm1_ticks();
    fm1_timer5_ack();
    fm1_input_tick();
    acc += t - last;
    last = t;
    while (acc >= 1000u * FM1_TICKS_PER_US) {
        acc -= 1000u * FM1_TICKS_PER_US;
        ms++;
    }
    if (++sub == 5u) {
        sub = 0;
        usb_poll();
    }
}
extern void isr_timer5(void);

/* ---- screen: ST7789 240x240, RGB565 sent high byte first (colours below are pre-swapped) ---- */
#define C(x) ((uint16_t)((((x) >> 8) | ((x) << 8)) & 0xFFFFu))
enum { RED = 0xF800, GRN = 0x07E0, BLU = 0x001F, WHT = 0xFFFF, BLK = 0, DIM = 0x2104, CYN = 0x07FF, YEL = 0xFFE0 };
static uint16_t row_px[240];

static void lcd_cmd(uint8_t c, const uint8_t *d, uint32_t n)
{
    static uint8_t buf[4];
    uint32_t i;
    fm1_lcd_send_cmd(c);
    fm1_lcd_wait();
    fm1_lcd_deselect();
    if (!n)
        return;
    for (i = 0; i < n; i++)
        buf[i] = d[i];
    fm1_lcd_send_data(buf, n);
    fm1_lcd_wait();
    fm1_lcd_deselect();
}

static void lcd_init(void)
{
    static const uint8_t colmod = 0x55, madctl = 0x00;
    fm1_lcd_hw_init();
    fm1_delay_ms(50);
    lcd_cmd(0x01, 0, 0);                        /* SWRESET */
    fm1_delay_ms(150);
    lcd_cmd(0x11, 0, 0);                        /* SLPOUT */
    fm1_delay_ms(120);
    lcd_cmd(0x3A, &colmod, 1);                  /* RGB565 */
    lcd_cmd(0x36, &madctl, 1);                  /* top-left origin, RGB */
    lcd_cmd(0x21, 0, 0);                        /* INVON: this panel is IPS */
    lcd_cmd(0x13, 0, 0);                        /* NORON */
    lcd_cmd(0x29, 0, 0);                        /* DISPON: without it the panel stays dark */
    fm1_lcd_baud(4);
}

static void lcd_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint16_t rgb)
{
    uint8_t a[4];
    uint32_t i;
    for (i = 0; i < w; i++)
        row_px[i] = C(rgb);
    a[0] = 0; a[1] = (uint8_t)x; a[2] = 0; a[3] = (uint8_t)(x + w - 1u);
    lcd_cmd(0x2A, a, 4);
    a[1] = (uint8_t)y; a[3] = (uint8_t)(y + h - 1u);
    lcd_cmd(0x2B, a, 4);
    lcd_cmd(0x2C, 0, 0);
    for (i = 0; i < h; i++) {
        fm1_lcd_send_data(row_px, w * 2u);
        fm1_lcd_wait();
        fm1_lcd_deselect();
    }
}

/* ---- the update (ota.c): the installer's M-UPGRADE session over USB-MIDI ---- */
static uint8_t flash_ok;                        /* the expected flash part: the update may write it */
static uint32_t ota_now_ms(void) { return ms; }
static void ota_idle(void) { fm1_wdt_feed(); }
static int ota_in_area(uint32_t off, uint32_t n) { return FL_IN(off, n, OTA_AREA, OTA_AREA + OTA_AREA_LEN); }
static int ota_erase(uint32_t off)
{
    uint32_t took;
    if (!ota_in_area(off, 0x1000u) || (off & 0xFFFu))
        return -8;
    return fl_erase4k(off, &took);
}
static int ota_prog(uint32_t off, const void *p, uint32_t n)
{
    if (!ota_in_area(off, n))
        return -8;
    return fl_write(off, p, n);
}
static int ota_fread(uint32_t off, void *p, uint32_t n)
{
    uint8_t *d = p;
    while (n) {                                 /* 256-byte windows with interrupts off */
        uint32_t k = n > 256u ? 256u : n, f = irq_save();
        int rc = FL_FAR(fl_read_ram)(off, d, k);
        irq_restore(f);
        if (rc)
            return rc;
        off += k;
        d += k;
        n -= k;
    }
    return 0;
}
static void ota_show(uint32_t step, int32_t code)   /* the steps as a bar across the bottom; red on a failure */
{
    lcd_rect(0, 200, 240, 24, BLK);
    if (step < 9u)
        lcd_rect(0, 200, step * 40u, 24, CYN);
    else
        lcd_rect(0, 200, 240, 24, code == 1 ? GRN : RED);
}
static void ota_commit(const uint8_t *parm)
{
    guard.pending = 0;                          /* an intentional reset, not a failed boot */
    guard.failed = 0;
    usb_detach();
    fm1_delay_ms(30);
    fm1_enter_update(parm);
}

static void draw_dec8(uint32_t x, uint32_t y, uint32_t v);
/* a fault: red screen with the record as numbers for 20 s, then reset; the record in fm1_crash survives and is shown on the next boot ('c') */
static void fm1_fault(const fm1_crash_t *c)
{
    uint32_t i, v;
    lcd_rect(0, 0, 240, 240, RED);
    /* show the record as decimal numbers (white on red): vector, pc, rets, sp. Photograph this and send it. */
    for (i = 0; i < 4u; i++) {
        v = i == 0 ? c->vec : i == 1 ? c->pc : i == 2 ? c->rets : c->sp;
        draw_dec8(10, 10u + i * 40u, v);
    }
    for (i = 0; i < 20u * 20u; i++) {            /* about 20 s, then reboot */
        fm1_wdt_feed();
        fm1_delay_ms(50);
    }
    fm1_reboot();
}

/* ---- Revolver: audio, events, screen ---- */
#define HALF_FRAMES 128u                    /* a multiple of EVO_BLK; 2.9 ms at 44.1 kHz */
#define HALF_WORDS (HALF_FRAMES * 2u)
#define OUT_SHIFT 7                         /* Q15 -> 24 bit, -6 dBFS ceiling (as Felucca) */
static int32_t abuf[2u * HALF_WORDS] __attribute__((aligned(4)));
static int32_t outl[HALF_FRAMES], outr[HALF_FRAMES];
static evo_t synth;

/* main loop -> audio ISR, one writer and one reader */
enum { EV_NOTE_ON, EV_NOTE_OFF, EV_SET, EV_RESET, EV_SEQSET, EV_SEQRUN, EV_PRESET };
static struct { uint8_t t, a, b; } evq[32];
static volatile uint8_t evq_w, evq_r;
static void ev_push(uint8_t t, uint8_t a, uint8_t b)
{
    uint8_t n = (uint8_t)((evq_w + 1u) & 31u);
    if (n == evq_r)
        return;                              /* full: drop */
    evq[evq_w].t = t; evq[evq_w].a = a; evq[evq_w].b = b;
    RING_PUBLISH();
    evq_w = n;
}

static volatile uint32_t audio_halves, audio_max_us, audio_last_us;
static uint32_t over_budget;
void fm1_alnk0_irq(void)
{
    uint8_t p = fm1_audio_pending();
    uint32_t t0 = fm1_ticks(), i;
    fm1_audio_ack_aux(p);
    if (p & FM1_AUDIO_HALF) {
        uint32_t half = fm1_audio_free_half(), us;
        int32_t *o = &abuf[half * HALF_WORDS];
        while (evq_r != evq_w) {
            switch (evq[evq_r].t) {
            case EV_NOTE_ON:  evo_note_on(&synth, evq[evq_r].a, evq[evq_r].b); break;
            case EV_NOTE_OFF: evo_note_off(&synth, evq[evq_r].a); break;
            case EV_SET:      evo_set(&synth, evq[evq_r].a, evq[evq_r].b); break;
            case EV_SEQSET:   evo_seq_set(&synth, evq[evq_r].a >> 4, evq[evq_r].a & 15, evq[evq_r].b); break;
            case EV_SEQRUN:   if (evq[evq_r].a) evo_seq_start(&synth); else evo_seq_stop(&synth); break;
            case EV_PRESET:   synth.lite = 0; over_budget = 0; evo_seq_stop(&synth); evo_all_off(&synth); evo_preset(&synth.patch, evq[evq_r].a); break;
            default:          evo_seq_stop(&synth); evo_all_off(&synth); evo_patch_init(&synth.patch); break;
            }
            evq_r = (uint8_t)((evq_r + 1u) & 31u);
        }
        evo_render(&synth, outl, outr, HALF_FRAMES);
        for (i = 0; i < HALF_FRAMES; i++) {
            o[2u * i] = outl[i] * (1 << OUT_SHIFT);
            o[2u * i + 1u] = outr[i] * (1 << OUT_SHIFT);
        }
        fm1_audio_ack_half();
        audio_halves++;
        us = (fm1_ticks() - t0) / FM1_TICKS_PER_US;
        audio_last_us = us;
        if (us > audio_max_us)
            audio_max_us = us;
        /* a half is 128 frames = 2902 us. Over 83 % three times running: bypass the effects, then the 4-pole filter */
        if (us > 2400u) {
            if (++over_budget >= 3u) { over_budget = 0; if (synth.lite < 2u) synth.lite++; }
        } else
            over_budget = 0;
    }
}
extern void isr_alnk0(void);

/* 3x5 digits, drawn from rectangles */
static const uint16_t DIG[10] = { 0x7B6F, 0x2C97, 0x73E7, 0x73CF, 0x5BC9, 0x79CF, 0x79EF, 0x7249, 0x7BEF, 0x7BCF };
static void draw_num(uint32_t x, uint32_t y, uint32_t v, uint16_t col)
{
    uint32_t d, r, c, k;
    lcd_rect(x, y, 3u * 20u, 30u, BLK);
    for (d = 0; d < 3u; d++) {
        uint32_t dv = d == 0 ? (v / 100u) % 10u : d == 1 ? (v / 10u) % 10u : v % 10u;
        for (r = 0; r < 5u; r++)
            for (c = 0; c < 3u; c++) {
                k = 14u - (r * 3u + c);
                if ((DIG[dv] >> k) & 1u)
                    lcd_rect(x + d * 20u + c * 6u, y + r * 6u, 5, 5, col);
            }
    }
}

static void draw_dec8(uint32_t x, uint32_t y, uint32_t v)
{
    uint32_t d, r, c, k, dv, div = 10000000u;
    for (d = 0; d < 8u; d++, div /= 10u) {
        dv = (v / div) % 10u;
        for (r = 0; r < 5u; r++)
            for (c = 0; c < 3u; c++) {
                k = 14u - (r * 3u + c);
                if ((DIG[dv] >> k) & 1u)
                    lcd_rect(x + d * 28u + c * 7u, y + r * 6u, 6, 5, WHT);
            }
    }
}

static const uint8_t PMAXV[EVO_NPARAMS] = {
#define X(i, n, s, lo, hi, d) hi,
    EVO_PARAM_LIST(X)
#undef X
};

static void show_bar(uint32_t y, uint32_t v, uint32_t max, uint16_t col, uint32_t *shown)
{
    uint32_t w = max ? v * 232u / max : 0u;
    if (w == *shown)
        return;
    *shown = w;
    if (w)
        lcd_rect(4, y, w, 12, col);
    if (w < 232u)
        lcd_rect(4u + w, y, 232u - w, 12, DIM);
}

#define KEY_X(i) (4u + ((i) % 9u) * 26u)
#define KEY_Y(i) (150u + ((i) / 9u) * 22u)

static void load_preset_shadow(uint32_t n, int32_t *val, uint8_t seqv[4][16])
{
    evo_patch_t pt;
    uint32_t i;
    evo_preset(&pt, (int)n);
    for (i = 0; i < EVO_NPARAMS; i++)
        val[i] = pt.p[i];
    for (i = 0; i < 64u; i++)
        seqv[i >> 4][i & 15] = pt.seq[i >> 4][i & 15];
}

static void app_main(void)
{
    uint32_t i, shown_keys = 0, last_buttons = 0, bar_a = ~0u, bar_b = ~0u;
    uint32_t idx = 0, last_idx = ~0u, last_val = ~0u, octave = 0;
    int32_t val_shadow[EVO_NPARAMS];
    uint8_t seqv[4][16];
    uint32_t seq_edit = 0, lane = 0, step = 0, seq_running = 0, last_seq_edit = ~0u, preset, last_preset = ~0u, last_cpu = 0;
    {
        uint32_t f = irq_save();
        {
            uint32_t id = FL_FAR(fl_jedec_ram)();
            flash_ok = id == 0x856014u || id == 0xB36014u;   /* the two 1 MiB parts found in FM-1 units (as Felucca 1.8.2+) */
        }
        irq_restore(f);
        if (flash_ok)
            ota_boot_cleanup();
    }
    evo_init(&synth);
    for (i = 0; i < EVO_NPARAMS; i++)
        val_shadow[i] = synth.patch.p[i];
    for (i = 0; i < 4u * 16u; i++)
        seqv[i >> 4][i & 15] = 102;
    preset = 1;                                         /* boots into FAT BASS */
    ev_push(EV_PRESET, (uint8_t)preset, 0);
    load_preset_shadow(preset, val_shadow, seqv);
    lcd_init();
    lcd_rect(0, 0, 240, 240, BLK);
    for (i = 0; i < 27; i++)
        lcd_rect(KEY_X(i), KEY_Y(i), 24, 20, DIM);
    fm1_input_init();
    usb_start();
    fm1_timer5_start(isr_timer5, 4);
    for (i = 0; i < 2u * HALF_WORDS; i++)
        abuf[i] = 0;
    fm1_audio_init(abuf, HALF_WORDS, isr_alnk0, 3);   /* attaches a vector: must come before the lock */
    fm1_guard_lock_top();
    fm1_irq_enable_all();
    fm1_lcd_backlight(1);
    for (;;) {
        uint32_t now = ms, d;
        int32_t s;
        fm1_wdt_feed();
        usb_retry(now);
        if (usb.uboot_req) {
            usb_detach();
            fm1_delay_ms(30);
            fm1_enter_uboot();
        }
        ota_service();
        if (usb.ota_req) {
            usb.ota_req = 0;
            if (flash_ok)
                ota_session();
            lcd_rect(0, 0, 240, 240, BLK);
            last_idx = last_val = ~0u; bar_a = bar_b = ~0u; shown_keys = ~0u;
        }
        if (!boots_ok && now > 2000u) {
            boots_ok = 1;
            guard.pending = 0;
            guard.failed = 0;
        }
        /* encoders: 0 picks the parameter, 1 changes it by 1, 2 by 10 */
        s = fm1_enc_take(0);
        if (s) {
            int32_t n;
            if (seq_edit) { n = (int32_t)step + s; step = (uint32_t)(n < 0 ? 0 : n > 15 ? 15 : n); }
            else          { n = (int32_t)idx + s;  idx = (uint32_t)(n < 0 ? 0 : n > 127 ? 127 : n); }
        }
        s = fm1_enc_take(1) + 10 * fm1_enc_take(2);
        if (s && seq_edit) {
            int32_t n = (int32_t)seqv[lane][step] + s;
            n = n < 0 ? 0 : n > 102 ? 102 : n;
            seqv[lane][step] = (uint8_t)n;
            ev_push(EV_SEQSET, (uint8_t)(lane * 16u + step), (uint8_t)n);
        } else if (s) {
            int32_t n = val_shadow[idx] + s, mx = PMAXV[idx];
            n = n < 0 ? 0 : n > mx ? mx : n;
            val_shadow[idx] = n;
            ev_push(EV_SET, (uint8_t)idx, (uint8_t)n);
        }
        /* buttons: 0 octave down, 1 octave up, 2 back to the factory patch, 7/8 previous/next patch, 3 start/stop the sequencer,
         * 4 parameter / sequence editing, 5 next sequence (4 lanes) */
        d = fm1_in.buttons & ~last_buttons;
        last_buttons = fm1_in.buttons;
        if ((d & 1u) && octave > 0u) octave--;
        if ((d & 2u) && octave < 3u) octave++;
        if ((d & 64u) || (d & 128u)) {                    /* buttons 7 / 8: previous / next factory patch */
            preset = (d & 128u) ? (preset + 1u) % EVO_NPRESETS : (preset + EVO_NPRESETS - 1u) % EVO_NPRESETS;
            seq_running = 0;
            ev_push(EV_PRESET, (uint8_t)preset, 0);
            load_preset_shadow(preset, val_shadow, seqv);
            last_idx = last_val = ~0u; bar_a = bar_b = ~0u;
        }
        if (d & 8u) { seq_running ^= 1u; ev_push(EV_SEQRUN, (uint8_t)seq_running, 0); }
        if (d & 16u) seq_edit ^= 1u;
        if (d & 32u) lane = (lane + 1u) & 3u;
        if (d & 4u) {                                       /* button 3: back to the factory patch */
            seq_running = 0;
            ev_push(EV_PRESET, (uint8_t)preset, 0);
            load_preset_shadow(preset, val_shadow, seqv);
            last_idx = last_val = ~0u; bar_a = bar_b = ~0u;
        }
        /* the keys: bit 0 = F3 (MIDI 53) */
        if (shown_keys != fm1_in.notes) {
            uint32_t ch = shown_keys ^ fm1_in.notes;
            for (i = 0; i < 27u; i++)
                if (ch & (1u << i)) {
                    uint32_t on = (fm1_in.notes >> i) & 1u;
                    int note = 53 + (int)i + 12 * ((int)octave - 1);
                    ev_push(on ? EV_NOTE_ON : EV_NOTE_OFF, (uint8_t)(note < 0 ? 0 : note > 127 ? 127 : note), 100);
                    lcd_rect(KEY_X(i), KEY_Y(i), 24, 20, on ? CYN : DIM);
                }
            shown_keys = fm1_in.notes;
        }
        {
            uint32_t a_num = seq_edit ? lane * 16u + step : idx;
            uint32_t b_num = seq_edit ? seqv[lane][step] : (uint32_t)val_shadow[idx];
            if (seq_edit != last_seq_edit) {            /* the two modes use different colours: green = sequencer */
                last_seq_edit = seq_edit; last_idx = last_val = ~0u; bar_a = bar_b = ~0u;
            }
            if (a_num != last_idx || b_num != last_val) {
                draw_num(10, 10, a_num, seq_edit ? GRN : YEL);
                draw_num(130, 10, b_num, WHT);
                last_idx = a_num;
                last_val = b_num;
            }
            show_bar(60, b_num, seq_edit ? 102u : PMAXV[idx], seq_edit ? GRN : WHT, &bar_a);
            show_bar(80, a_num, seq_edit ? 63u : 127u, seq_edit ? GRN : YEL, &bar_b);
            lcd_rect(4, 130, 10, 8, seq_running ? RED : DIM);
            {                                           /* CPU load of the audio interrupt, and the safety state */
                static uint32_t cpu_w = ~0u, lite_shown = ~0u;
                uint32_t us = audio_max_us;
                if (now - last_cpu >= 500u) { last_cpu = now; audio_max_us = 0; }
                show_bar(220, us > 2902u ? 2902u : us, 2902u, us > 2400u ? RED : (us > 2000u ? YEL : GRN), &cpu_w);
                if (synth.lite != lite_shown) { lite_shown = synth.lite; lcd_rect(200, 130, 30, 8, lite_shown ? RED : DIM); }
            }
            if (preset != last_preset) { draw_num(130, 100, preset, CYN); last_preset = preset; }
        }
        for (i = 0; i < 4; i++)
            lcd_rect(4u + i * 20u, 110, 16, 8, i == octave ? GRN : DIM);
        for (i = 0; i < 14; i++)
            fm1_led_key(i, (fm1_in.buttons >> i) & 1u);
        for (i = 0; i < 27; i++)
            fm1_led_key(14u + i, (fm1_in.notes >> i) & 1u);
        lcd_rect(232, 232, 8, 8, usb.config ? ((now >> 9) & 1u ? GRN : DIM) : RED);
    }
}

void fm1_cstart(void)
{
    uint32_t *s, *d;
    fm1_time_init();
    fm1_wdt_arm(0x0D);
    if (guard.magic != 0x48575431u || guard.pending > 1u || guard.failed > 1u) {
        guard.magic = 0x48575431u;
        guard.failed = 0;
        guard.pending = 0;
    }
    if (guard.pending)
        guard.failed++;
    guard.pending = 1;
    if (guard.failed >= 2u) {
        guard.failed = 0;
        guard.pending = 0;
        fm1_enter_uboot();
    }
    fm1_irq_init();
    for (d = _bss_start; d < _bss_end; d++)
        *d = 0;
    for (s = _data_load, d = _data_start; d < _data_end; s++, d++)
        *d = *s;
    for (s = _rt_load, d = _rt_start; d < _rt_end; s++, d++)
        *d = *s;
    fm1_guard_enable(FM1_GUARD_STACK | FM1_GUARD_WRITE | FM1_GUARD_BUS | FM1_GUARD_PC);
    app_main();
    for (;;)
        ;
}
