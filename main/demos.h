/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/* The built-in demo pieces (step 12): each a list for the demo player, the patch it's played on,
 * and a few settings changed for it (put back when it ends). demos.c is written by
 * tools/make_demos.py. From step 18 a piece can use both parts (Split or Layer). */
#pragma once
#include "seq.h"

typedef struct { int param, value; } demo_set_t;        /* param -1 ends the list */
typedef struct {
    const char *title, *by;
    int slot;                                           /* the patch, 0-based */
    const demo_set_t *sets;
    const seq_event_t *ev;
    int n;
    /* step 18: two parts (as synth_parts_t: PARTS_SINGLE, PARTS_SPLIT or PARTS_LAYER) */
    int mode, split;                                    /* split: the lowest key of Part A */
    int slot_b;                                         /* Part B's patch, -1 none */
    const demo_set_t *sets_b;                           /* changed on Part B for the piece */
    int oct_a, oct_b, balance;
} demo_t;

extern const demo_t g_demos[];
extern const int g_demo_count;
