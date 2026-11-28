/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the Revolver authors */
/* Program parameters 0..127, numbered and ranged as in the Evolver manual's "Program Parameter Data" table
 * (MIDI implementation). X(index, ENUM_NAME, "name", min, max, default). The defaults are this project's
 * own: a plain one-oscillator saw patch, so a fresh start makes a sound. */
#pragma once

#define EVO_PARAM_LIST(X) \
    X(0,   OSC1_FREQ,    "Osc1 Freq",      0, 120, 60) \
    X(1,   OSC1_FINE,    "Osc1 Fine",      0, 100, 50) \
    X(2,   OSC1_SHAPE,   "Osc1 Shape",     0, 102, 0) \
    X(3,   OSC1_LEVEL,   "Osc1 Level",     0, 100, 60) \
    X(4,   OSC2_FREQ,    "Osc2 Freq",      0, 120, 60) \
    X(5,   OSC2_FINE,    "Osc2 Fine",      0, 100, 50) \
    X(6,   OSC2_SHAPE,   "Osc2 Shape",     0, 102, 0) \
    X(7,   OSC2_LEVEL,   "Osc2 Level",     0, 100, 0) \
    X(8,   OSC3_FREQ,    "Osc3 Freq",      0, 120, 60) \
    X(9,   OSC3_FINE,    "Osc3 Fine",      0, 100, 50) \
    X(10,  OSC3_WAVE,    "Osc3 Wave",      0, 127, 0) \
    X(11,  OSC3_LEVEL,   "Osc3 Level",     0, 100, 0) \
    X(12,  OSC4_FREQ,    "Osc4 Freq",      0, 120, 60) \
    X(13,  OSC4_FINE,    "Osc4 Fine",      0, 100, 50) \
    X(14,  OSC4_WAVE,    "Osc4 Wave",      0, 127, 0) \
    X(15,  OSC4_LEVEL,   "Osc4 Level",     0, 100, 0) \
    X(16,  FILT_FREQ,    "Filt Freq",      0, 164, 120) \
    X(17,  FILT_ENV_AMT, "Filt Env Amt",   0, 198, 99) \
    X(18,  FILT_ATK,     "Filt Atk",       0, 110, 0) \
    X(19,  FILT_DEC,     "Filt Dec",       0, 110, 60) \
    X(20,  FILT_SUS,     "Filt Sus",       0, 100, 100) \
    X(21,  FILT_REL,     "Filt Rel",       0, 110, 40) \
    X(22,  RESONANCE,    "Resonance",      0, 100, 0) \
    X(23,  FILT_KEY,     "Filt Key Amt",   0, 100, 0) \
    X(24,  VCA_LEVEL,    "VCA Level",      0, 100, 0) \
    X(25,  VCA_ENV_AMT,  "VCA Env Amt",    0, 100, 99) \
    X(26,  VCA_ATK,      "VCA Atk",        0, 110, 0) \
    X(27,  VCA_DEC,      "VCA Dec",        0, 110, 60) \
    X(28,  VCA_SUS,      "VCA Sus",        0, 100, 100) \
    X(29,  VCA_REL,      "VCA Rel",        0, 110, 40) \
    X(30,  OUT_PAN,      "Out Pan",        0, 6, 3) \
    X(31,  PROG_VOLUME,  "Prog Volume",    0, 100, 100) \
    X(32,  FB_FREQ,      "FB Freq",        0, 48, 0) \
    X(33,  FB_AMT,       "FB Amt",         0, 100, 0) \
    X(34,  GRUNGE,       "Grunge",         0, 1, 0) \
    X(35,  DLY1_TIME,    "Delay1 Time",    0, 166, 0) \
    X(36,  DLY1_LEVEL,   "Delay1 Level",   0, 100, 0) \
    X(37,  DLY_FB_IN,    "Dly FB to Input",0, 100, 0) \
    X(38,  DLY_FB_FILT,  "Dly FB to Filter",0, 100, 0) \
    X(39,  OUTPUT_HACK,  "Output Hack",    0, 14, 0) \
    X(40,  LFO1_FREQ,    "LFO1 Freq",      0, 160, 0) \
    X(41,  LFO1_SHAPE,   "LFO1 Shape",     0, 4, 0) \
    X(42,  LFO1_AMT,     "LFO1 Amt",       0, 200, 0) \
    X(43,  LFO1_DEST,    "LFO1 Dest",      0, 68, 0) \
    X(44,  LFO2_FREQ,    "LFO2 Freq",      0, 160, 0) \
    X(45,  LFO2_SHAPE,   "LFO2 Shape",     0, 4, 0) \
    X(46,  LFO2_AMT,     "LFO2 Amt",       0, 200, 0) \
    X(47,  LFO2_DEST,    "LFO2 Dest",      0, 68, 0) \
    X(48,  ENV3_AMT,     "Env3 Amt",       0, 198, 99) \
    X(49,  ENV3_DEST,    "Env3 Dest",      0, 68, 0) \
    X(50,  ENV3_ATK,     "Env3 Atk",       0, 110, 0) \
    X(51,  ENV3_DEC,     "Env3 Dec",       0, 110, 60) \
    X(52,  ENV3_SUS,     "Env3 Sus",       0, 100, 100) \
    X(53,  ENV3_REL,     "Env3 Rel",       0, 110, 40) \
    X(54,  TRIGGER_SEL,  "Trigger Sel",    0, 13, 0) \
    X(55,  KEY_XPOSE,    "Key Off/Xpose",  0, 73, 37) \
    X(56,  SEQ1_DEST,    "Seq1 Dest",      0, 75, 0) \
    X(57,  SEQ2_DEST,    "Seq2 Dest",      0, 75, 0) \
    X(58,  SEQ3_DEST,    "Seq3 Dest",      0, 75, 0) \
    X(59,  SEQ4_DEST,    "Seq4 Dest",      0, 75, 0) \
    X(60,  NOISE_VOL,    "Noise Vol",      0, 100, 0) \
    X(61,  EXT_VOL,      "Ext In Vol",     0, 100, 0) \
    X(62,  EXT_MODE,     "Ext In Mode",    0, 3, 0) \
    X(63,  INPUT_HACK,   "Input Hack",     0, 14, 0) \
    X(64,  GLIDE1,       "Glide Osc1",     0, 200, 0) \
    X(65,  OSC_SYNC,     "Osc Sync",       0, 1, 0) \
    X(66,  TEMPO,        "Prog Tempo",     30, 250, 120) \
    X(67,  CLK_DIV,      "Prog Clk Div",   0, 12, 0) \
    X(68,  GLIDE2,       "Glide Osc2",     0, 200, 0) \
    X(69,  SLOP,         "Osc Slop",       0, 5, 0) \
    X(70,  BEND_RANGE,   "Pitch Bend Rng", 0, 12, 2) \
    X(71,  KEY_MODE,     "Key Mode",       0, 5, 0) \
    X(72,  GLIDE3,       "Glide Osc3",     0, 200, 0) \
    X(73,  FM_4_3,       "FM 4->3",        0, 100, 0) \
    X(74,  SHAPEMOD3,    "Shape Mod Osc3", 0, 4, 0) \
    X(75,  RING_4_3,     "Ring Mod 4->3",  0, 100, 0) \
    X(76,  GLIDE4,       "Glide Osc4",     0, 200, 0) \
    X(77,  FM_3_4,       "FM 3->4",        0, 100, 0) \
    X(78,  SHAPEMOD4,    "Shape Mod Osc4", 0, 4, 0) \
    X(79,  RING_3_4,     "Ring Mod 3->4",  0, 100, 0) \
    X(80,  FILT_POLES,   "Filt Poles",     0, 1, 1) \
    X(81,  FILT_ENV_VEL, "Filt Env Vel",   0, 100, 0) \
    X(82,  FILT_AUDIO,   "Filt Audio Mod", 0, 100, 0) \
    X(83,  FILT_SPLIT,   "Filt Split",     0, 100, 0) \
    X(84,  HPF,          "HPF Cutoff",     0, 199, 0) \
    X(85,  MOD1_SRC,     "Mod1 Source",    0, 24, 0) \
    X(86,  MOD1_AMT,     "Mod1 Amt",       0, 198, 99) \
    X(87,  MOD1_DEST,    "Mod1 Dest",      0, 68, 0) \
    X(88,  ENV_SHAPE,    "Env Shape",      0, 1, 0) \
    X(89,  VCA_ENV_VEL,  "VCA Env Vel",    0, 100, 0) \
    X(90,  MOD2_SRC,     "Mod2 Source",    0, 24, 0) \
    X(91,  MOD2_AMT,     "Mod2 Amt",       0, 198, 99) \
    X(92,  MOD2_DEST,    "Mod2 Dest",      0, 68, 0) \
    X(93,  MOD3_SRC,     "Mod3 Source",    0, 24, 0) \
    X(94,  MOD3_AMT,     "Mod3 Amt",       0, 198, 99) \
    X(95,  MOD3_DEST,    "Mod3 Dest",      0, 68, 0) \
    X(96,  MOD4_SRC,     "Mod4 Source",    0, 24, 0) \
    X(97,  MOD4_AMT,     "Mod4 Amt",       0, 198, 99) \
    X(98,  MOD4_DEST,    "Mod4 Dest",      0, 68, 0) \
    X(99,  DLY2_TIME,    "Delay2 Time",    0, 166, 0) \
    X(100, DLY2_LEVEL,   "Delay2 Level",   0, 100, 0) \
    X(101, DLY3_TIME,    "Delay3 Time",    0, 166, 0) \
    X(102, DLY3_LEVEL,   "Delay3 Level",   0, 100, 0) \
    X(103, DISTORTION,   "Distortion",     0, 199, 0) \
    X(104, LFO3_FREQ,    "LFO3 Freq",      0, 160, 0) \
    X(105, LFO3_SHAPE,   "LFO3 Shape",     0, 4, 0) \
    X(106, LFO3_AMT,     "LFO3 Amt",       0, 200, 0) \
    X(107, LFO3_DEST,    "LFO3 Dest",      0, 68, 0) \
    X(108, LFO4_FREQ,    "LFO4 Freq",      0, 160, 0) \
    X(109, LFO4_SHAPE,   "LFO4 Shape",     0, 4, 0) \
    X(110, LFO4_AMT,     "LFO4 Amt",       0, 200, 0) \
    X(111, LFO4_DEST,    "LFO4 Dest",      0, 68, 0) \
    X(112, ENV3_DELAY,   "Env3 Delay",     0, 100, 0) \
    X(113, ENV3_VEL,     "Env3 Vel",       0, 100, 0) \
    X(114, EXT_PEAK_AMT, "Ext Peak Amt",   0, 198, 99) \
    X(115, EXT_PEAK_DST, "Ext Peak Dest",  0, 68, 0) \
    X(116, EXT_EF_AMT,   "Ext EF Amt",     0, 198, 99) \
    X(117, EXT_EF_DST,   "Ext EF Dest",    0, 68, 0) \
    X(118, VEL_AMT,      "Velocity Amt",   0, 198, 99) \
    X(119, VEL_DEST,     "Velocity Dest",  0, 68, 0) \
    X(120, WHEEL_AMT,    "Mod Wheel Amt",  0, 198, 99) \
    X(121, WHEEL_DEST,   "Mod Wheel Dest", 0, 68, 0) \
    X(122, PRESS_AMT,    "Pressure Amt",   0, 198, 99) \
    X(123, PRESS_DEST,   "Pressure Dest",  0, 68, 0) \
    X(124, BREATH_AMT,   "Breath Amt",     0, 198, 99) \
    X(125, BREATH_DEST,  "Breath Dest",    0, 68, 0) \
    X(126, FOOT_AMT,     "Foot Amt",       0, 198, 99) \
    X(127, FOOT_DEST,    "Foot Dest",      0, 68, 0)

enum {
#define X(i, n, s, lo, hi, d) EVO_##n = i,
    EVO_PARAM_LIST(X)
#undef X
    EVO_NPARAMS = 128
};
