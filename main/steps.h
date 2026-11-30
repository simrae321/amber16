/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/*
 * The step sequencer (step 16): 8 patterns of up to 16 steps, in 16th notes. Each step is a note
 * or a rest, and can be accented (played harder) or slid (held into the next note, so a legato
 * patch glides). Each pattern keeps its own tempo, length, note length and swing.
 *
 * It runs on the engine's task, like the arpeggiator, and plays into it. The keyboard comes through
 * steps_midi() first:
 *   - recording: each key pressed is written into the step at the cursor (or, while it plays, the
 *     step playing), and the cursor moves on; the key sounds as usual;
 *   - transpose: while it plays, a key moves the pattern (C4 = as written) and isn't played itself.
 * Plain C, so it can be tested on a PC. The patterns are kept in NVS by patch.c's store task.
 *
 * Step 34: each pattern also has a drum part, played with the notes, at the same tempo, length and
 * swing (but not transposed, nor shortened by the note length). With Rec on, the pads write into it
 * (steps_drum_rec): while playing, into the nearest step; while stopped, into the cursor's step,
 * which stays put so several drums can go on one step.
 */
#pragma once
#include <stdint.h>
#include <stdbool.h>

#define STEPS_MAX      16
#define STEPS_PATTERNS 8

enum { ST_ON = 1, ST_ACCENT = 2, ST_SLIDE = 4 };
typedef struct { uint8_t note, flags; } step_t;
typedef struct {
    uint8_t len;            /* 1..16 */
    uint8_t bpm;            /* 40..240 */
    uint8_t gate;           /* 10..100 % of a step */
    uint8_t swing;          /* 50..75 %: how much of each pair of steps the first gets */
    step_t s[STEPS_MAX];
    /* step 34: the drums, one bit a drum (bit n = drums.h's drum n) for each step, and which of those
     * hits are accented. Added at the end, so a pattern saved before step 34 is the start of one. */
    uint16_t drums[STEPS_MAX];
    uint16_t drum_acc[STEPS_MAX];
} pattern_t;
#define STEPS_PATTERN_V1_SIZE (4 + 2 * STEPS_MAX)     /* a pattern as saved before step 34 */

typedef void (*steps_out_t)(uint8_t status, uint8_t d1, uint8_t d2);
typedef void (*steps_drum_out_t)(int drum, uint8_t velocity);      /* step 34 */
typedef void (*steps_click_out_t)(bool bar);                         /* step 35: a beat (bar: the first of a bar) */

void steps_init(float sample_rate, steps_out_t out);
void steps_defaults(void);                      /* the starting patterns (two to try, six empty) */
bool steps_midi(uint8_t status, uint8_t d1, uint8_t d2);   /* true: used up (not to be played) */
void steps_tick(int frames);
void steps_set_drum_out(steps_drum_out_t out);     /* step 34: where the drum part plays */
void steps_drum_rec(int drum, uint8_t velocity);   /* step 34: a pad hit (engine's task), recorded if Rec is on */
/* Step 35: the metronome. While it's on and a pattern plays, every fourth step (each beat) calls the
 * click function, with bar true on the pattern's first step. Off when it starts. */
void steps_set_click_out(steps_click_out_t out);
void steps_metronome(bool on);                     /* the screen's task */
/* Step 38: a one-bar count-in. Play pressed with Rec on: four clicks (the first higher) at the pattern's
 * tempo, Tick on or not, then the pattern starts and recording begins. A note or pad hit in the count-in's
 * last half beat goes into step 1 (a beat early is still on the 1); earlier ones sound but aren't recorded.
 * steps_count_in(): the beat being counted (1..4), 0 when not counting in. */
int steps_count_in(void);
bool steps_metronome_on(void);

/* the screen's side */
pattern_t *steps_pattern(int i);                /* to read and edit; call steps_edited() after */
void steps_edited(int i);
void steps_select(int i);                       /* while playing: from the start of its next bar */
int steps_selected(void);
void steps_play(bool on);
bool steps_playing(void);
int steps_pos(void);                            /* the step playing, -1 when stopped */
void steps_record(bool on);
bool steps_recording(void);
int steps_cursor(void);
void steps_set_cursor(int i);
void steps_transpose_mode(bool on);
bool steps_transposing(void);
int steps_transpose(void);                      /* semitones */
uint8_t steps_key(int note);                    /* the velocity it's holding a note with, 0 = none */
uint32_t steps_dirty(void);                     /* patterns changed since steps_clean(): a bit each */
void steps_clean(uint32_t bits);
unsigned steps_changes(void);                   /* goes up on any change, for redrawing */
