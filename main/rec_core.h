/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/*
 * Recording (step 27): the parts that don't touch the card, so they can be tested on a PC.
 *
 *   The ring: the audio task puts each block in (rec_ring_put, never waits); the card's task takes
 *   them out (rec_ring_get). One writer, one reader, on different cores: no locks, just ordered
 *   counters. Full (the card stalled for seconds): the block is dropped and counted.
 *
 *   The WAV header: 512 bytes (a JUNK chunk pads it), so the sound starts on a card sector and every
 *   write after it is whole sectors: the card's fastest way.
 */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define REC_RATE 48000
#define REC_HEADER 512

typedef struct {
    int16_t *buf;                       /* interleaved left, right */
    uint32_t frames;                    /* its size, in frames (a power of two) */
    volatile uint32_t w, r;             /* frames ever put in and taken out */
    volatile uint32_t dropped;          /* frames that didn't fit */
} rec_ring_t;

void rec_ring_init(rec_ring_t *g, int16_t *buf, uint32_t frames);
void rec_ring_put(rec_ring_t *g, const float *l, const float *r, int n);      /* the audio task */
uint32_t rec_ring_level(const rec_ring_t *g);                                  /* frames waiting */
uint32_t rec_ring_get(rec_ring_t *g, int16_t *out, uint32_t max_frames);       /* the card's task */

/* the header for data_bytes of 16-bit stereo sound */
void rec_wav_header(uint8_t h[REC_HEADER], uint32_t data_bytes);
