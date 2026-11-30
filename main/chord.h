/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/*
 * Step 39: the keyboard guide's music theory. It names the chord being held, says which notes
 * are in a scale, and guesses the key of a sequencer pattern. It's plain C, with no screen and
 * no engine, so it can be tested on a PC.
 *
 * Notes are spelt the way chord charts usually spell them: C Db D Eb E F F# G Ab A Bb B.
 */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

enum {
    SC_OFF, SC_MAJOR, SC_MINOR, SC_MAJ_PENT, SC_MIN_PENT, SC_BLUES,
    SC_DORIAN, SC_MIXOLYDIAN, SC_HARM_MINOR, SC_COUNT
};

const char *chord_note(int pc);                 /* a pitch class's name, 0 = C */

/* The chord the held keys make (vel[n] != 0: key n held), written into buf, e.g. "Cmaj7",
 * "Am/C", "G5" or "min 3rd" for two notes. False (and buf empty) for no keys, one note, or
 * notes it can't name. */
bool chord_identify(const uint8_t vel[128], char *buf, size_t cap);

uint16_t scale_mask(int root, int scale);       /* bit n: pitch class n is in the scale; 0 for SC_OFF */
const char *scale_name(int scale);              /* "minor pentatonic" */
const char *scale_short(int scale);             /* "Min pent", for a button */

/* The major or minor key that suits notes best, from how much each pitch class is used
 * (weight[12]) and the first note's pitch class (or -1). False if there are no notes. */
bool scale_guess(const int weight[12], int first, int *root, int *scale);
