/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/*
 * Random sounds (step 26), kept apart from the screen so they can be tested on a PC.
 *
 *   New:     a fresh sound of a family (bass, lead, pad...), each setting picked within ranges that
 *            suit it, so what comes out is playable rather than noise; sometimes a route or two in
 *            the mod matrix, and often the XY pad wired up.
 *   Mutate:  the sound as it is, nudged (a few settings a little) or shaken (more, further).
 *
 * The arpeggiator, the voices' mode and the master volume are left alone by Mutate; New sets the
 * arpeggiator off. "Keep effects" leaves chorus, delay and reverb as they are.
 */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "engine.h"

enum { RND_ANY, RND_BASS, RND_LEAD, RND_PAD, RND_PLUCK, RND_KEYS, RND_FX, RND_FAMILIES };

const char *rnd_family_name(int f);             /* "Any", "Bass", ... */

/* A new sound into v[] (P_COUNT settings). cur: the sound now (for "keep effects"); seed: changes
 * each time (the screen passes the time). Returns the family actually used (Any picks one). */
int rnd_new(int family, const uint8_t cur[P_COUNT], bool keep_fx, uint32_t seed, uint8_t v[P_COUNT]);

/* The sound in v[], changed in place: strength 1 a nudge, 2 a shake. */
void rnd_mutate(uint8_t v[P_COUNT], int strength, bool keep_fx, uint32_t seed);
