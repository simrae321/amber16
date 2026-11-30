/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/*
 * The sound engine (step 2): 16-voice analogue-style synth, plain C (no FreeRTOS or ESP-IDF), so it
 * can be built and tested on a PC. One task owns it (synth.c).
 *
 * Each voice: two oscillators a few cents apart (saw, pulse or triangle; the saw and pulse band-limited
 * with PolyBLEP; the pulse's width can be swept by the LFO), a sub-oscillator an octave below and
 * noise, mixed, through a resonant filter (12 dB low-pass, 24 dB ladder low-pass, high-pass or
 * band-pass), shaped by the amp envelope and velocity (step 6). The filter's cutoff moves with its own envelope, the keyboard and the LFO.
 * Grown from the October engine (Synth\main\synth_engine.c).
 *
 * The KeyLab Essential 49 mk3's 9 knobs and 9 faders set the 18 parameters below, by their CC
 * numbers (any channel). Also: CC1 mod wheel (vibrato, and from step 7 the filter and wah), channel
 * and polyphonic aftertouch (vibrato, filter, wah), CC7 volume (as CC85), CC64 sustain pedal,
 * CC120/123 silence, pitch bend (range on More).
 */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define ENGINE_BLOCK  32        /* frames per render call; the envelopes and modulation step per block */
#define ENGINE_VOICES 16

/* the parameters, each 0..127: the KeyLab's knobs 1-9 and faders 1-9, then the six on the touchscreen's
 * "More" page (step 3), the eight on its "FX" page (step 5), the seven on its "Osc" page (step 6)
 * and the five for the mod wheel and aftertouch on "More" (step 7), which have no control of their own */
enum {
    P_CUTOFF, P_RESO, P_FENV, P_KEYTRACK, P_MIX, P_DETUNE, P_LFO_RATE, P_LFO_FILTER, P_GLIDE,
    P_AMP_A, P_AMP_D, P_AMP_S, P_AMP_R, P_FLT_A, P_FLT_D, P_FLT_S, P_FLT_R, P_VOLUME,
    P_LFO_SHAPE, P_BEND_RANGE, P_VEL_AMP, P_VEL_FILTER, P_OSC2_OCT, P_VIB_DEPTH,
    P_CHORUS, P_CHORUS_RATE, P_DLY_TIME, P_DLY_FB, P_DLY_LEVEL, P_REV_TIME, P_REV_TONE, P_REV_LEVEL,
    P_OSC1_WAVE, P_OSC2_WAVE, P_PW, P_PWM, P_SUB, P_NOISE, P_FILTER_TYPE,
    P_WHEEL_FILTER, P_WHEEL_WAH, P_AT_VIB, P_AT_FILTER, P_AT_WAH,
    P_ARP, P_ARP_TEMPO, P_ARP_DIV, P_ARP_OCT, P_ARP_GATE, P_ARP_LATCH,
    P_ARP_SYNC,
    P_VOICE_MODE, P_UNISON, P_UNI_DETUNE,
    P_LEVEL,                    /* step 13: the patch's own level; P_VOLUME is the master, kept out of patches */
    /* step 18: a second LFO, one for each voice, and the modulation matrix: six routes, each a source,
     * a destination and an amount (64 = none). The sources and destinations are stored as their
     * numbers (MS_*, MD_*), not spread over 0..127 */
    P_LFO2_RATE, P_LFO2_SHAPE, P_LFO2_SYNC, P_LFO2_FADE,
    P_MOD1_SRC, P_MOD1_DST, P_MOD1_AMT, P_MOD2_SRC, P_MOD2_DST, P_MOD2_AMT,
    P_MOD3_SRC, P_MOD3_DST, P_MOD3_AMT, P_MOD4_SRC, P_MOD4_DST, P_MOD4_AMT,
    P_MOD5_SRC, P_MOD5_DST, P_MOD5_AMT, P_MOD6_SRC, P_MOD6_DST, P_MOD6_AMT,
    /* step 19: osc 2 hard-synced to osc 1, ring modulation (osc 1 x osc 2) as a mixer channel, and drive */
    P_SYNC, P_RING, P_DRIVE, P_DRIVE_TYPE,
    P_COUNT
};
#define P_KEYLAB 18             /* the first 18 are on the KeyLab */
#define P_MORE_FIRST P_LFO_SHAPE
#define P_MORE_COUNT 6
#define P_FX_FIRST   P_CHORUS
#define P_FX_COUNT   8
#define P_OSC_FIRST  P_OSC1_WAVE
#define P_OSC_COUNT  7
#define P_EXPR_FIRST P_WHEEL_FILTER                     /* step 7: what the mod wheel and aftertouch do */
#define P_EXPR_COUNT 5
#define P_ARP_FIRST  P_ARP                              /* step 8: the arpeggiator (arp.c) */
#define P_ARP_COUNT  7                                  /* with Sync (step 9) */
#define P_VOICE_FIRST P_VOICE_MODE                      /* step 10: poly / mono / legato, and unison */
#define P_VOICE_COUNT 3
#define P_LFO2_FIRST P_LFO2_RATE                        /* step 18 */
#define P_TONE_FIRST P_SYNC                             /* step 19 */
#define P_TONE_COUNT 4
#define P_LFO2_COUNT 4
#define MOD_SLOTS    6
#define P_MOD_SRC(i) (P_MOD1_SRC + 3 * (i))
#define P_MOD_DST(i) (P_MOD1_DST + 3 * (i))
#define P_MOD_AMT(i) (P_MOD1_AMT + 3 * (i))

/* the matrix's sources and destinations (step 18) */
enum { MS_OFF, MS_LFO1, MS_LFO2, MS_FENV, MS_AENV, MS_VEL, MS_KEY, MS_WHEEL, MS_TOUCH, MS_RANDOM, MS_BEND,
       MS_FIXED, MS_PAD_X, MS_PAD_Y, MS_COUNT };            /* (Fixed: step 19, always 1; the XY pad: step 25) */
enum { MD_OFF, MD_PITCH, MD_OSC2, MD_PW, MD_MIX, MD_CUTOFF, MD_RESO, MD_LEVEL, MD_NOISE, MD_SUB, MD_LFO2_RATE,
       MD_FENV, MD_DRIVE, MD_RING, MD_COUNT };              /* (Drive and Ring: step 19) */
void engine_param_text_for(int p, int raw, char *b, size_t n);   /* the text at another value (step 21) */
const char *engine_mod_src_name(int s);
const char *engine_mod_dst_name(int d);
const char *engine_mod_src_help(int s);                 /* a few words on what it is */

void engine_init(float sample_rate);

/* A MIDI channel message, any channel. */
void engine_midi(uint8_t status, uint8_t d1, uint8_t d2);

/* Render ENGINE_BLOCK stereo frames (through the effects) into left[] and right[], within -1..1.
 * dry (may be NULL): the same block, mono, before the effects (for the oscilloscope). */
void engine_render(float *left, float *right, float *dry);
const char *engine_fx_memory(void);

/* for the screen's graphs (step 14): the newest voice now, read from the screen's task */
typedef struct {
    float fc;                       /* its filter cutoff with everything moving it (0: nothing playing) */
    float amp, flt;                 /* its envelopes' levels, 0..1 */
    int amp_stage, flt_stage;       /* 0 idle, 1 attack, 2 decay, 3 sustain, 4 release */
    int voices;
} engine_live_t;
void engine_live(engine_live_t *out);
float engine_base_cutoff(void);                 /* the Cutoff knob's frequency */
float engine_filter_db(float hz, float fc);     /* the filter's gain (type, resonance as set) */                             /* where the effects' delay lines went */

int engine_active_voices(void);

/* The parameters, for the screen (safe to read from another task: single bytes). */
int engine_param_value(int p);                                  /* 0..127, as the control last set it */
bool engine_param_shared(int p);       /* step 24: the reverb's time and tone, Part A's for both parts */
/* step 25: the XY pad, -1..1 on each axis (0, 0: the centre). Both parts' matrices hear it, as they do
 * the mod wheel; the engine glides to it over a few milliseconds, so a finger never zips. */
void engine_set_pad(float x, float y);
uint8_t engine_param_cc(int p);                                 /* 0 for those with no control */
uint8_t engine_param_initial(int p);
/* step 37: the master fader (0..127) in dB: -72 at 1, 0 at 127, even steps (0 is off); and its gain now */
#define ENGINE_MASTER_DB(v) (-72.0f + 72.0f * (float)((v) - 1) / 126.0f)
float engine_master_gain(void);                            /* the starting sound's value */
const char *engine_param_name(int p);
void engine_param_text(int p, char *buf, size_t cap);           /* in words and units: "1.2 kHz", "40 ms" */
int engine_last_param(void);                                    /* the one moved last, -1 none yet */

/* Set one directly (the touchscreen, a patch): only on the engine's own task, like engine_midi.
 * mark: show it as the one moved last (not when a whole patch loads). */
void engine_set_param(int p, int value, bool mark);

/* Two parts (step 17): A (0) and B (1), each a whole patch. The voices are shared. Without a part,
 * the functions here mean the part being edited (engine_midi: Part A). */
#define ENGINE_PARTS 2
void engine_midi_part(int part, uint8_t status, uint8_t d1, uint8_t d2);   /* notes and controls for one part */
void engine_set_param_part(int part, int p, int v, bool mark);
int engine_param_value_part(int part, int p);
void engine_set_part_gain(int part, float gain);        /* the balance between them */
void engine_set_part_pan(int part, float pan);          /* step 22: -1 left .. +1 right */
void engine_set_edit_part(int part);                    /* the one the screen and the KeyLab's controls change */
int engine_edit_part(void);
int engine_part_voices(int part);                       /* sounding now, for one part */
