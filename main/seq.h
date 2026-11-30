/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/*
 * The demo player (step 12): plays a list of timed MIDI messages into the synth, as if they came
 * from the keyboard (so the arpeggiator, mono and the pedal all work), on the engine's own task.
 * Plain C, so it can be tested on a PC. The built-in pieces are in demos.c; MIDI files from the
 * card are turned into the same list by smf.c.
 */
#pragma once
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    uint32_t ms;            /* when, from the start */
    uint8_t status, d1, d2; /* a channel message (the channel is ignored) */
} seq_event_t;

typedef void (*seq_out_t)(uint8_t status, uint8_t d1, uint8_t d2);

void seq_init(float sample_rate, seq_out_t out);
void seq_tick(int frames);                      /* the engine's task, before each block */

/* from the screen's task */
void seq_play(const seq_event_t *ev, int n);    /* the list must stay put until it has finished */
void seq_stop(void);
bool seq_playing(void);                         /* false once a stop (or the end) has taken effect */
uint32_t seq_pos_ms(void);
uint32_t seq_len_ms(void);
uint8_t seq_key(int note);                      /* the velocity it's holding a note with, 0 = none */
