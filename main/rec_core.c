/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/* Recording's ring and header: see rec_core.h. */
#include "rec_core.h"
#include <string.h>
#include <math.h>

void rec_ring_init(rec_ring_t *g, int16_t *buf, uint32_t frames)
{
    g->buf = buf;
    g->frames = frames;
    g->w = g->r = 0;
    g->dropped = 0;
}

static inline int16_t s16(float x)
{
    x = x > 1.0f ? 1.0f : x < -1.0f ? -1.0f : x;
    return (int16_t)lrintf(x * 32767.0f);
}

void rec_ring_put(rec_ring_t *g, const float *l, const float *r, int n)
{
    const uint32_t w = g->w, rd = __atomic_load_n(&g->r, __ATOMIC_ACQUIRE);
    if (g->frames - (w - rd) < (uint32_t)n) { g->dropped += (uint32_t)n; return; }   /* full: drop, never wait */
    for (int i = 0; i < n; i++) {
        uint32_t k = ((w + (uint32_t)i) & (g->frames - 1)) * 2;
        g->buf[k] = s16(l[i]);
        g->buf[k + 1] = s16(r[i]);
    }
    __atomic_store_n(&g->w, w + (uint32_t)n, __ATOMIC_RELEASE);
}

uint32_t rec_ring_level(const rec_ring_t *g)
{
    return __atomic_load_n(&g->w, __ATOMIC_ACQUIRE) - g->r;
}

uint32_t rec_ring_get(rec_ring_t *g, int16_t *out, uint32_t max_frames)
{
    const uint32_t rd = g->r, avail = __atomic_load_n(&g->w, __ATOMIC_ACQUIRE) - rd;
    uint32_t n = avail < max_frames ? avail : max_frames;
    uint32_t first = g->frames - (rd & (g->frames - 1));            /* up to the end of the buffer */
    if (first > n) first = n;
    memcpy(out, g->buf + (rd & (g->frames - 1)) * 2, first * 4);
    if (n > first) memcpy(out + first * 2, g->buf, (n - first) * 4);
    __atomic_store_n(&g->r, rd + n, __ATOMIC_RELEASE);
    return n;
}

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

void rec_wav_header(uint8_t h[REC_HEADER], uint32_t data_bytes)
{
    memset(h, 0, REC_HEADER);
    memcpy(h, "RIFF", 4);
    put32(h + 4, REC_HEADER - 8 + data_bytes);
    memcpy(h + 8, "WAVE", 4);
    memcpy(h + 12, "fmt ", 4);
    put32(h + 16, 16);
    put16(h + 20, 1);                           /* PCM */
    put16(h + 22, 2);                           /* stereo */
    put32(h + 24, REC_RATE);
    put32(h + 28, REC_RATE * 4);
    put16(h + 32, 4);
    put16(h + 34, 16);
    memcpy(h + 36, "JUNK", 4);                  /* padding, so the sound starts at 512 */
    put32(h + 40, REC_HEADER - 44 - 8);
    memcpy(h + REC_HEADER - 8, "data", 4);
    put32(h + REC_HEADER - 4, data_bytes);
}
