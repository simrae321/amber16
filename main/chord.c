/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/*
 * Step 39: chord names, scales and key guessing for the keyboard guide (see chord.h).
 */
#include "chord.h"
#include <stdio.h>
#include <string.h>

static const char *const s_note[12] = { "C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
const char *chord_note(int pc) { return s_note[((pc % 12) + 12) % 12]; }

#define B(n) (1u << (n))
typedef struct { uint16_t mask; const char *suffix; } shape_t;

/* In order of preference: when the same notes make two chords and neither has its root in the
 * bass, the one listed first is named. The "no 5th" shapes are how 7ths are often played. */
static const shape_t s_shape[] = {
    { B(0) | B(4) | B(7), "" },
    { B(0) | B(3) | B(7), "m" },
    { B(0) | B(3) | B(6), "dim" },
    { B(0) | B(4) | B(8), "aug" },
    { B(0) | B(5) | B(7), "sus4" },
    { B(0) | B(2) | B(7), "sus2" },
    { B(0) | B(4) | B(7) | B(10), "7" },
    { B(0) | B(4) | B(7) | B(11), "maj7" },
    { B(0) | B(3) | B(7) | B(10), "m7" },
    { B(0) | B(3) | B(6) | B(10), "m7b5" },
    { B(0) | B(3) | B(6) | B(9), "dim7" },
    { B(0) | B(3) | B(7) | B(11), "m(maj7)" },
    { B(0) | B(4) | B(7) | B(9), "6" },
    { B(0) | B(3) | B(7) | B(9), "m6" },
    { B(0) | B(5) | B(7) | B(10), "7sus4" },
    { B(0) | B(4) | B(8) | B(10), "7#5" },
    { B(0) | B(4) | B(6) | B(10), "7b5" },
    { B(0) | B(2) | B(4) | B(7), "add9" },
    { B(0) | B(2) | B(3) | B(7), "m(add9)" },
    { B(0) | B(2) | B(4) | B(7) | B(10), "9" },
    { B(0) | B(2) | B(4) | B(7) | B(11), "maj9" },
    { B(0) | B(2) | B(3) | B(7) | B(10), "m9" },
    { B(0) | B(2) | B(4) | B(7) | B(9), "6/9" },
    { B(0) | B(1) | B(4) | B(7) | B(10), "7b9" },
    { B(0) | B(3) | B(4) | B(7) | B(10), "7#9" },
    { B(0) | B(2) | B(3) | B(5) | B(7) | B(10), "m11" },
    { B(0) | B(2) | B(4) | B(7) | B(9) | B(10), "13" },
    { B(0) | B(4) | B(10), "7" },
    { B(0) | B(4) | B(11), "maj7" },
    { B(0) | B(3) | B(10), "m7" },
    { B(0) | B(2) | B(4) | B(10), "9" },
};
#define SHAPES (int)(sizeof(s_shape) / sizeof(s_shape[0]))

static const char *const s_interval[12] = {
    "", "min 2nd", "maj 2nd", "min 3rd", "maj 3rd", "4th", "tritone", "5th", "min 6th", "maj 6th", "min 7th", "maj 7th"
};

static uint16_t rotate(uint16_t set, int root)  /* the set, as intervals above root */
{
    uint16_t r = 0;
    for (int pc = 0; pc < 12; pc++) if (set & B(pc)) r |= B((pc - root + 12) % 12);
    return r;
}

bool chord_identify(const uint8_t vel[128], char *buf, size_t cap)
{
    if (cap) buf[0] = 0;
    uint16_t set = 0;
    int bass = -1, count = 0;
    for (int n = 0; n < 128; n++)
        if (vel[n]) {
            if (bass < 0) bass = n % 12;
            if (!(set & B(n % 12))) count++;
            set |= B(n % 12);
        }
    if (count < 2) return false;
    if (count == 2) {
        int other = 0;
        for (int pc = 0; pc < 12; pc++) if ((set & B(pc)) && pc != bass) other = pc;
        int iv = (other - bass + 12) % 12;
        if (iv == 7) snprintf(buf, cap, "%s5", chord_note(bass));         /* a power chord */
        else if (iv == 5) snprintf(buf, cap, "%s5/%s", chord_note(other), chord_note(bass));
        else snprintf(buf, cap, "%s", s_interval[iv]);
        return true;
    }
    int best = -1, best_root = 0, best_score = 1 << 30;
    for (int root = 0; root < 12; root++) {
        if (!(set & B(root))) continue;
        uint16_t m = rotate(set, root);
        for (int s = 0; s < SHAPES; s++)
            if (s_shape[s].mask == m) {
                int score = s + (root == bass ? 0 : 1000);      /* the root in the bass first */
                if (score < best_score) { best_score = score; best = s; best_root = root; }
                break;
            }
    }
    if (best < 0) return false;
    if (best_root == bass) snprintf(buf, cap, "%s%s", chord_note(best_root), s_shape[best].suffix);
    else snprintf(buf, cap, "%s%s/%s", chord_note(best_root), s_shape[best].suffix, chord_note(bass));
    return true;
}

static const uint16_t s_scale[SC_COUNT] = {
    [SC_OFF]        = 0,
    [SC_MAJOR]      = B(0) | B(2) | B(4) | B(5) | B(7) | B(9) | B(11),
    [SC_MINOR]      = B(0) | B(2) | B(3) | B(5) | B(7) | B(8) | B(10),
    [SC_MAJ_PENT]   = B(0) | B(2) | B(4) | B(7) | B(9),
    [SC_MIN_PENT]   = B(0) | B(3) | B(5) | B(7) | B(10),
    [SC_BLUES]      = B(0) | B(3) | B(5) | B(6) | B(7) | B(10),
    [SC_DORIAN]     = B(0) | B(2) | B(3) | B(5) | B(7) | B(9) | B(10),
    [SC_MIXOLYDIAN] = B(0) | B(2) | B(4) | B(5) | B(7) | B(9) | B(10),
    [SC_HARM_MINOR] = B(0) | B(2) | B(3) | B(5) | B(7) | B(8) | B(11),
};
static const char *const s_scale_name[SC_COUNT] = {
    "off", "major", "minor", "major pentatonic", "minor pentatonic", "blues", "dorian", "mixolydian", "harmonic minor"
};
static const char *const s_scale_short[SC_COUNT] = {
    "Off", "Major", "Minor", "Maj pent", "Min pent", "Blues", "Dorian", "Mixolyd.", "Harm min"
};

uint16_t scale_mask(int root, int scale)
{
    if (scale <= SC_OFF || scale >= SC_COUNT) return 0;
    uint16_t r = 0;
    for (int i = 0; i < 12; i++) if (s_scale[scale] & B(i)) r |= B((i + root) % 12);
    return r;
}
const char *scale_name(int scale) { return scale >= 0 && scale < SC_COUNT ? s_scale_name[scale] : ""; }
const char *scale_short(int scale) { return scale >= 0 && scale < SC_COUNT ? s_scale_short[scale] : ""; }

bool scale_guess(const int weight[12], int first, int *root, int *scale)
{
    int total = 0;
    for (int i = 0; i < 12; i++) total += weight[i];
    if (!total) return false;
    long best = -(1L << 30);
    for (int sc = SC_MAJOR; sc <= SC_MINOR; sc++)
        for (int r = 0; r < 12; r++) {
            uint16_t m = scale_mask(r, sc);
            long in = 0, out = 0;
            for (int pc = 0; pc < 12; pc++) { if (m & B(pc)) in += weight[pc]; else out += weight[pc]; }
            /* fit first; then, between keys with the same notes (C major and A minor), the one
             * whose home note starts the pattern, is used most, and has its fifth and third used */
            int third = (r + (sc == SC_MAJOR ? 4 : 3)) % 12;
            long score = 1000L * (in - 3 * out) + (r == first ? 400 : 0)
                       + 20L * weight[r] + 8L * weight[(r + 7) % 12] + 4L * weight[third];
            if (score > best) { best = score; *root = r; *scale = sc; }
        }
    return true;
}
