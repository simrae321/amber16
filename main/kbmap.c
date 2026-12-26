/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
#include "kbmap.h"
#include <ctype.h>
#include <string.h>

/* the KeyLab CCs each knob (A1-A4, B1-B4) sets: Cutoff, Resonance, Filter env, LFO > filter; Amp
 * attack, Amp decay, Amp sustain, Amp release (engine.c s_def) */
static const uint8_t MPK_PLAY[8] = { 74, 71, 76, 16, 73, 75, 79, 72 };

static volatile bool s_mpk;
static int s_nrpn_msb = -1, s_nrpn_lsb = -1;    /* the NRPN chosen (CC 99, 98), for data entry (CC 6) */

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
    s_nrpn_msb = s_nrpn_lsb = -1;
    s_mpk = product && has(product, "mpk") && has(product, "play");
    return s_mpk;
}

/* which knob sent this (0-3 Bank A, 4-7 Bank B), or -1 */
static int mpk_knob(const midi_msg_t *m)
{
    switch (m->d1) {
    case 74: return 0;
    case 71: return 1;
    case 91: return 2;
    case 93: return 3;
    case 73: return 4;
    case 72: return 5;
    case 99: s_nrpn_msb = m->d2; return -1;
    case 98: s_nrpn_lsb = m->d2; return -1;
    case 6:  return s_nrpn_msb == 55 && s_nrpn_lsb == 0 ? 6 : s_nrpn_msb == 55 && s_nrpn_lsb == 3 ? 7 : -1;
    default: return -1;
    }
}

void kbmap_msg(midi_msg_t *m)
{
    if (!s_mpk || (m->status & 0xF0) != 0xB0) return;
    const int k = mpk_knob(m);
    if (k >= 0) m->d1 = MPK_PLAY[k];
}
