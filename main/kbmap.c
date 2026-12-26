/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
#include "kbmap.h"
#include <ctype.h>
#include <string.h>

/* the MPK Mini Play mk3's CC 70..77 -> the KeyLab CCs of Cutoff, Resonance, Filter env, LFO > filter,
 * Amp attack, Amp decay, Amp sustain, Amp release (engine.c s_def) */
static const uint8_t MPK_PLAY[8] = { 74, 71, 76, 16, 73, 75, 79, 72 };

static volatile const uint8_t *s_map;   /* for CC 70..77, or NULL: as it is */

static bool has(const char *s, const char *w)   /* s contains w, any case */
{
    const size_t n = strlen(w);
    for (; *s; s++) {
        size_t i = 0;
        while (i < n && s[i] && tolower((unsigned char)s[i]) == w[i]) i++;
        if (i == n) return true;
    }
    return false;
}

bool kbmap_select(const char *product)
{
    s_map = product && has(product, "mpk") && has(product, "play") ? MPK_PLAY : NULL;
    return s_map != NULL;
}

void kbmap_msg(midi_msg_t *m)
{
    const uint8_t *map = (const uint8_t *)s_map;
    if (map && (m->status & 0xF0) == 0xB0 && m->d1 >= 70 && m->d1 <= 77) m->d1 = map[m->d1 - 70];
}
