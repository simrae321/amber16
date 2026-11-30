/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/* Playback's header reading and ring: see play_core.h. */
#include "play_core.h"
#include <string.h>

static uint32_t get32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

const char *play_wav_parse(const uint8_t *h, size_t n, uint32_t file_bytes, play_wav_t *o)
{
    memset(o, 0, sizeof *o);
    if (n < 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) return "Not a WAV file";
    bool fmt = false;
    size_t at = 12;
    while (at + 8 <= n) {
        const uint8_t *c = h + at;
        uint32_t size = get32(c + 4);
        if (!memcmp(c, "fmt ", 4)) {
            if (at + 8 + 16 > n || size < 16) return "Not a WAV file";
            uint16_t tag = get16(c + 8), ch = get16(c + 10), bits = get16(c + 22);
            uint32_t rate = get32(c + 12);
            if (tag == 0xFFFE && size >= 40 && at + 8 + 26 <= n) tag = get16(c + 32);   /* "extensible": the real format */
            if (tag != 1) return "Only plain (PCM) WAVs play";
            if (bits != 16) return "Only 16-bit WAVs play";
            if (ch != 1 && ch != 2) return "Only mono or stereo WAVs play";
            if (rate != PLAY_RATE) return "Only 48 kHz WAVs play";
            o->channels = ch;
            fmt = true;
        } else if (!memcmp(c, "data", 4)) {
            if (!fmt) return "Not a WAV file";
            o->data_off = (uint32_t)at + 8;
            if (o->data_off > file_bytes) return "The file is cut short";
            uint32_t left = file_bytes - o->data_off;
            /* unfinished (0, or the "unknown" 0xFFFFFFFF) or longer than the file: to the end of the file */
            o->data_bytes = size == 0 || size > left ? left : size;
            o->frames = o->data_bytes / (2u * o->channels);
            o->data_bytes = o->frames * 2u * o->channels;
            return NULL;
        }
        at += 8 + (size_t)size + (size & 1);        /* chunks are padded to even sizes */
    }
    return fmt ? "No sound found in the file" : "Not a WAV file";
}

void play_ring_init(play_ring_t *g, int16_t *buf, uint32_t frames)
{
    g->buf = buf;
    g->frames = frames;
    g->w = g->r = 0;
}

uint32_t play_ring_level(const play_ring_t *g)
{
    return __atomic_load_n(&g->w, __ATOMIC_ACQUIRE) - __atomic_load_n(&g->r, __ATOMIC_ACQUIRE);
}

uint32_t play_ring_space(const play_ring_t *g) { return g->frames - play_ring_level(g); }

void play_ring_put(play_ring_t *g, const int16_t *src, uint32_t n, int channels)
{
    const uint32_t w = g->w, mask = g->frames - 1;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t k = ((w + i) & mask) * 2;
        if (channels == 2) { g->buf[k] = src[2 * i]; g->buf[k + 1] = src[2 * i + 1]; }
        else g->buf[k] = g->buf[k + 1] = src[i];
    }
    __atomic_store_n(&g->w, w + n, __ATOMIC_RELEASE);
}

uint32_t play_ring_mix(play_ring_t *g, float *l, float *r, uint32_t n, float g0, float g1)
{
    const uint32_t rd = g->r, avail = __atomic_load_n(&g->w, __ATOMIC_ACQUIRE) - rd, mask = g->frames - 1;
    uint32_t m = avail < n ? avail : n;
    const float k = 1.0f / 32768.0f, step = n ? (g1 - g0) / (float)n : 0;
    float gain = g0;
    for (uint32_t i = 0; i < m; i++, gain += step) {
        const int16_t *s = g->buf + ((rd + i) & mask) * 2;
        l[i] += s[0] * k * gain;
        r[i] += s[1] * k * gain;
    }
    __atomic_store_n(&g->r, rd + m, __ATOMIC_RELEASE);
    return m;
}
