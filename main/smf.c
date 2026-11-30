/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/* MIDI files: see smf.h. */
#include "smf.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_EVENTS 20000
#define MAX_TEMPOS 512

typedef struct { uint32_t tick, us_per_beat; } tempo_t;
typedef struct { uint32_t tick; uint32_t order; uint8_t s, a, b; } raw_t;

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }

static int cmp_raw(const void *x, const void *y)
{
    const raw_t *a = x, *b = y;
    if (a->tick != b->tick) return a->tick < b->tick ? -1 : 1;
    /* at the same moment: note-offs before note-ons, so a repeated note sounds again */
    int ao = (a->s & 0xF0) == 0x80 || ((a->s & 0xF0) == 0x90 && !a->b);
    int bo = (b->s & 0xF0) == 0x80 || ((b->s & 0xF0) == 0x90 && !b->b);
    if (ao != bo) return ao ? -1 : 1;
    return a->order < b->order ? -1 : a->order > b->order;
}
static int cmp_tempo(const void *x, const void *y)
{
    const tempo_t *a = x, *b = y;
    return a->tick < b->tick ? -1 : a->tick > b->tick;
}

int smf_parse(const uint8_t *buf, size_t len, seq_event_t **out, char *msg, int cap)
{
    *out = NULL;
    if (len < 14 || memcmp(buf, "MThd", 4) || be32(buf + 4) < 6) { snprintf(msg, (size_t)cap, "Not a MIDI file"); return -1; }
    int ntracks = be16(buf + 10);
    uint16_t div = be16(buf + 12);
    if (div & 0x8000) { snprintf(msg, (size_t)cap, "SMPTE-timed MIDI files aren't supported"); return -1; }
    if (!div) { snprintf(msg, (size_t)cap, "Not a MIDI file"); return -1; }
    raw_t *raw = malloc(sizeof(raw_t) * MAX_EVENTS);
    tempo_t *tempo = malloc(sizeof(tempo_t) * MAX_TEMPOS);
    if (!raw || !tempo) { free(raw); free(tempo); snprintf(msg, (size_t)cap, "Not enough memory"); return -1; }
    int nraw = 0, ntempo = 0;
    bool full = false;
    size_t pos = 8 + be32(buf + 4);
    for (int t = 0; t < ntracks && pos + 8 <= len; t++) {
        if (memcmp(buf + pos, "MTrk", 4)) { pos += 8 + be32(buf + pos + 4); t--; if (pos >= len) break; continue; }
        size_t end = pos + 8 + be32(buf + pos + 4);
        if (end > len) end = len;
        size_t p = pos + 8;
        uint32_t tick = 0;
        uint8_t run = 0;
        while (p < end) {
            uint32_t delta = 0;                      /* variable-length */
            for (int k = 0; k < 4 && p < end; k++) { uint8_t c = buf[p++]; delta = delta << 7 | (c & 0x7F); if (!(c & 0x80)) break; }
            tick += delta;
            if (p >= end) break;
            uint8_t st = buf[p];
            if (st & 0x80) { p++; if (st < 0xF0) run = st; } else st = run;
            if (st == 0xFF) {                        /* meta */
                if (p + 1 > end) break;
                uint8_t type = buf[p++];
                uint32_t l = 0;
                for (int k = 0; k < 4 && p < end; k++) { uint8_t c = buf[p++]; l = l << 7 | (c & 0x7F); if (!(c & 0x80)) break; }
                if (type == 0x51 && l == 3 && p + 3 <= end && ntempo < MAX_TEMPOS)
                    tempo[ntempo++] = (tempo_t){ tick, (uint32_t)buf[p] << 16 | (uint32_t)buf[p + 1] << 8 | buf[p + 2] };
                if (type == 0x2F) { p = end; break; }
                p += l;
                continue;
            }
            if (st == 0xF0 || st == 0xF7) {          /* SysEx: skip */
                uint32_t l = 0;
                for (int k = 0; k < 4 && p < end; k++) { uint8_t c = buf[p++]; l = l << 7 | (c & 0x7F); if (!(c & 0x80)) break; }
                p += l;
                continue;
            }
            if (st < 0x80) break;                    /* data with no status: give up on this track */
            uint8_t type = st & 0xF0;
            int nd = (type == 0xC0 || type == 0xD0) ? 1 : 2;
            if (p + (size_t)nd > end) break;
            uint8_t a = buf[p] & 0x7F, b = nd > 1 ? buf[p + 1] & 0x7F : 0;
            p += (size_t)nd;
            if ((st & 0x0F) == 9) continue;          /* the drums */
            bool keep = type == 0x80 || type == 0x90 || type == 0xE0 || (type == 0xB0 && (a == 1 || a == 64));
            if (!keep) continue;
            if (nraw >= MAX_EVENTS) { full = true; break; }
            raw[nraw] = (raw_t){ tick, (uint32_t)nraw, st, a, b };
            nraw++;
        }
        pos = end;
    }
    if (!nraw) { free(raw); free(tempo); snprintf(msg, (size_t)cap, "No notes in that file"); return -1; }
    qsort(raw, (size_t)nraw, sizeof(raw_t), cmp_raw);
    qsort(tempo, (size_t)ntempo, sizeof(tempo_t), cmp_tempo);
    seq_event_t *ev = malloc(sizeof(seq_event_t) * (size_t)nraw);
    if (!ev) { free(raw); free(tempo); snprintf(msg, (size_t)cap, "Not enough memory"); return -1; }
    /* ticks to milliseconds, through the tempo changes (120 BPM until the first) */
    double ms = 0.0, us_per_tick = 500000.0 / div;
    uint32_t last = 0;
    int ti = 0;
    for (int i = 0; i < nraw; i++) {
        while (ti < ntempo && tempo[ti].tick <= raw[i].tick) {
            ms += (tempo[ti].tick - last) * us_per_tick / 1000.0;
            last = tempo[ti].tick;
            us_per_tick = (double)tempo[ti].us_per_beat / div;
            ti++;
        }
        double t = ms + (raw[i].tick - last) * us_per_tick / 1000.0;
        ev[i] = (seq_event_t){ (uint32_t)(t + 0.5), raw[i].s, raw[i].a, raw[i].b };
    }
    free(raw);
    free(tempo);
    *out = ev;
    snprintf(msg, (size_t)cap, full ? "Long file: only the first %d events" : "%d events", nraw);
    return nraw;
}
