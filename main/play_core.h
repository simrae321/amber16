/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/*
 * Playing recordings back (step 31): the parts that don't touch the card, so they can be tested
 * on a PC.
 *
 *   The WAV header: any 16-bit PCM file at 48 kHz, mono or stereo, not only our own. Its chunks
 *   are walked to find "fmt " and "data". A recording cut short by the power going (its sizes never
 *   written) still plays: the data runs to the end of the file.
 *
 *   The ring: the card's task puts sound in (play_ring_put, as stereo); the audio task takes it out
 *   and adds it to what it's about to send (play_ring_mix), with the level eased across each block
 *   so moving the slider, starting or stopping never clicks. One writer, one reader, on different
 *   cores: no locks, just ordered counters, as in the recorder's ring.
 */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define PLAY_RATE 48000

typedef struct {
    uint16_t channels;                  /* 1 or 2 */
    uint32_t data_off;                  /* where the sound starts in the file */
    uint32_t data_bytes;                /* how much of it there is */
    uint32_t frames;                    /* = data_bytes / (2 * channels) */
} play_wav_t;

/* h: the first n bytes of the file (4 KB is plenty); file_bytes: its whole size. NULL: it plays;
 * otherwise why not ("Not a WAV file", "Only 48 kHz WAVs play" ...). */
const char *play_wav_parse(const uint8_t *h, size_t n, uint32_t file_bytes, play_wav_t *o);

typedef struct {
    int16_t *buf;                       /* interleaved left, right */
    uint32_t frames;                    /* its size, in frames (a power of two) */
    volatile uint32_t w, r;             /* frames ever put in and taken out */
} play_ring_t;

void play_ring_init(play_ring_t *g, int16_t *buf, uint32_t frames);
uint32_t play_ring_space(const play_ring_t *g);                   /* frames that would fit */
uint32_t play_ring_level(const play_ring_t *g);                   /* frames waiting */
/* the card's task: n frames of channels-channel sound (it must fit: check play_ring_space) */
void play_ring_put(play_ring_t *g, const int16_t *src, uint32_t n, int channels);
/* the audio task: adds up to n frames into l and r, the level going from g0 to g1 across them;
 * returns how many it had */
uint32_t play_ring_mix(play_ring_t *g, float *l, float *r, uint32_t n, float g0, float g1);
