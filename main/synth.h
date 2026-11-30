/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/*
 * The synth, as the audio task sees it: the engine (engine.c) behind two message queues.
 *
 *   synth_midi()                   the keyboard's messages (from the USB task)
 *   synth_set_param(), _load()     the touchscreen and patches (from the screen's task, step 3)
 *
 * Each queue has one task putting messages in, and synth_render() on the audio task taking them out,
 * so neither needs a lock. They take effect at the next block (1.3 ms).
 */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "midi.h"
#include "engine.h"

#define SYNTH_VOICES ENGINE_VOICES

/* Step 32: the KeyLab's pads (channel 10) play the drums (drums.c) rather than the synth. Their
 * notes and pressure stop here, so they no longer play low synth notes or bend them by pressure.
 * 0 puts them back as before. */
#define SYNTH_PAD_DRUMS 1

/* Two parts (step 17): how the keyboard reaches them.
 *   Single: everything to Part A, as before.
 *   Split:  keys below the split point to Part B (through the arpeggiator, with B's arp settings),
 *           the rest to Part A.
 *   Layer:  every key to both.
 * In Split and Layer, the arpeggiator and the step sequencer play Part B. */
enum { PARTS_SINGLE, PARTS_SPLIT, PARTS_LAYER };
typedef struct {
    uint8_t mode;           /* PARTS_* */
    uint8_t split;          /* the lowest key of Part A in Split (a MIDI note) */
    int8_t oct[2];          /* each part moved by octaves, -2..+2 */
    int8_t balance;         /* -12..+12 dB: below 0 turns B down, above 0 turns A down */
    int8_t pan[2];          /* step 22: each part's place, -100 (left) .. +100 (right), 0 centre */
} synth_parts_t;
/* The keyboard (step 20): octave buttons, -3..+3, and chord memory: up to SYNTH_CHORD_MAX notes, as
 * semitones from the key played (the first 0). With it on, every key plays the chord. Only the
 * keyboard's notes, not the demos'. Both take effect at the next block. */
#define SYNTH_CHORD_MAX 8
void synth_set_octave(int oct);
int synth_octave(void);
void synth_set_chord(const int8_t *iv, int n, bool on);     /* iv NULL: keep the chord, just turn it on or off */
int synth_chord(int8_t *iv, bool *on);                      /* the chord's size (0: none learned) */

void synth_set_parts(const synth_parts_t *p);                /* the screen's task; takes effect at the next block */
void synth_get_parts(synth_parts_t *p);
void synth_set_edit_part(int part);                         /* which part the screen and the KeyLab's knobs change */
int synth_edit_part(void);
void synth_load_part(int part, const uint8_t values[P_COUNT]);

void synth_init(float sample_rate);
void synth_midi(const midi_msg_t *m);                       /* the USB task only */
void synth_set_param(int p, int value);                     /* the screen's task only: a touch */
void synth_set_master(int v);               /* the master volume, 0..127 (step 13), without lighting its tile */
void synth_set_pad(float x, float y);              /* the XY pad (step 25): -1..1 each, 0 0 the centre */
void synth_pad(float *x, float *y);                /* where it was last put */
void synth_load(const uint8_t values[P_COUNT]);             /* the screen's task only: a whole patch */
void synth_render(float *left, float *right, float *dry, int frames);   /* frames: a multiple of ENGINE_BLOCK;
                                                                           dry (may be NULL): mono, before the effects */
/* Step 35: the metronome's click for this block (mono), kept apart from the synth's output so the
 * recorder doesn't take it. Call after synth_render(), on the audio task. */
void synth_click_render(float *out, int frames);
int synth_active_voices(void);                              /* sounding now, for the screen */
bool synth_settled(void);                                   /* the screen's changes have all reached the engine */
