/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Checks the step sequencer (step 16) on a PC, by what it sends to the engine.
 *   cc -O2 -I../main steps_test.c ../main/steps.c -lm -o steps_test && ./steps_test */
#include "steps.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define FS 48000
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); fails++; } } while (0)
typedef struct { long t; uint8_t s, a, b; } ev_t;
static ev_t ev[8192];
static int nev;
static long now;
static void out(uint8_t s, uint8_t a, uint8_t b) { if (nev < 8192) ev[nev++] = (ev_t){ now, s, a, b }; }
static void run(long frames) { for (long f = 0; f < frames; f += 32) { steps_tick(32); now += 32; } }
static int ons(int from, int *n, long *t, int *v, int max)
{
    int k = 0;
    for (int i = from; i < nev && k < max; i++)
        if (ev[i].s == 0x90 && ev[i].b) { n[k] = ev[i].a; t[k] = ev[i].t; if (v) v[k] = ev[i].b; k++; }
    return k;
}
static void reset(void) { steps_init(FS, out); nev = 0; now = 0; }
static void four(int i)                                     /* pattern i: C4 C#4 D4 D#4 at 120, no swing */
{
    pattern_t *p = steps_pattern(i);
    p->bpm = 120; p->swing = 50; p->len = 4; p->gate = 50;
    for (int k = 0; k < 4; k++) p->s[k] = (step_t){ (uint8_t)(60 + k), ST_ON };
}

int main(void)
{
    int n[256], v[256]; long t[256];
    /* 1. pattern 1 as given: notes, rests, accents, timing (124 BPM: a 16th is 5806 samples) */
    reset();
    steps_play(true);
    run(16L * 5806 + 100);
    int k = ons(0, n, t, v, 256);
    printf("1. pattern 1: %d notes in a bar:", k);
    for (int i = 0; i < k; i++) printf(" %d%s", n[i], v[i] == 127 ? "!" : "");
    printf("\n");
    int want[] = { 33, 33, 45, 31, 33, 36, 33, 33, 40, 38, 33, 31, 45, 36 };   /* A1 A1 A2 - G1 A1 C2 A1 A1 E2 - D2 A1 G1 A2 C2 */
    CHECK(k >= 14 && !memcmp(n, want, sizeof(want)));     /* (and the next bar's first) */
    CHECK(v[0] == 127 && v[1] == 90 && v[2] == 127);
    CHECK(labs(t[1] - t[0] - 5806) <= 32);
    /* the third step (A2) is followed by a rest: it ends at half a step (note length 50 %) */
    long off = -1;
    for (int i = 0; i < nev; i++) if (ev[i].s == 0x80 && ev[i].a == 45) { off = ev[i].t; break; }
    printf("   A2 lasts %ld samples (half a step: 2903)\n", off - t[2]);
    CHECK(labs(off - t[2] - 2903) <= 32);
    /* step 6 (A1) slides into step 7 (C2): C2 starts before A1 ends, at the same moment */
    int on_c = -1, off_a = -1;
    for (int i = 0; i < nev; i++) {
        if (ev[i].t >= 5 * 5806 - 40 && ev[i].t < 6 * 5806 + 40) {
            if (ev[i].s == 0x90 && ev[i].a == 36 && on_c < 0) on_c = i;
            if (ev[i].s == 0x80 && ev[i].a == 33 && ev[i].t > 5 * 5806 && off_a < 0) off_a = i;
        }
    }
    printf("   slide: C2 on (event %d) before A1 off (event %d), both at %ld\n", on_c, off_a, on_c >= 0 ? ev[on_c].t : -1);
    CHECK(on_c >= 0 && off_a > on_c && ev[on_c].t == ev[off_a].t);
    steps_play(false); run(64);
    int sounding = 0;
    for (int m = 0; m < 128; m++) sounding += steps_key(m) != 0;
    CHECK(!steps_playing() && sounding == 0);

    /* 2. swing 66 %: pairs of steps split 66/34 */
    reset();
    pattern_t *p = steps_pattern(2);
    p->bpm = 120; p->swing = 66; p->len = 4;
    for (int i = 0; i < 4; i++) p->s[i] = (step_t){ (uint8_t)(60 + i), ST_ON };
    steps_select(2); steps_play(true);
    run(FS);
    ons(0, n, t, NULL, 256);
    printf("2. swing 66: steps %ld and %ld samples (12000 a pair: 7920 / 4080)\n", t[1] - t[0], t[2] - t[1]);
    CHECK(labs(t[1] - t[0] - 7920) <= 32 && labs(t[2] - t[1] - 4080) <= 32);
    /* length 4: it loops after 4 */
    CHECK(n[4] == 60 && n[5] == 61);

    /* 3. recording, stopped: keys go into the steps from the cursor, and still sound */
    reset();
    steps_select(3);
    steps_set_cursor(2);
    steps_record(true);
    bool used = steps_midi(0x90, 50, 100);
    steps_midi(0x80, 50, 0);
    steps_midi(0x90, 52, 120);                              /* hard: accented */
    p = steps_pattern(3);
    printf("3. recorded: step 3 = %d (flags %d), step 4 = %d (flags %d), cursor %d; key used up: %d\n",
           p->s[2].note, p->s[2].flags, p->s[3].note, p->s[3].flags, steps_cursor(), used);
    CHECK(p->s[2].note == 50 && p->s[2].flags == ST_ON && p->s[3].note == 52 && p->s[3].flags == (ST_ON | ST_ACCENT));
    CHECK(steps_cursor() == 4 && !used && (steps_dirty() & (1u << 3)));
    steps_record(false);

    /* 4. transpose: while playing, a key moves the pattern and isn't played */
    reset();
    four(2);
    steps_select(2);
    steps_transpose_mode(true);
    steps_play(true); run(100);
    used = steps_midi(0x90, 63, 100);
    steps_midi(0x80, 63, 0);
    int before = nev;
    run(4L * 6000);
    k = ons(before, n, t, NULL, 256);
    printf("4. transpose: key E%s4 -> %+d; next notes %d %d (were 60.. 63)\n", "b", steps_transpose(), n[0], n[1]);
    CHECK(used && steps_transpose() == 3 && n[0] >= 63 && n[0] <= 66);
    steps_transpose_mode(false);

    /* 5. a new pattern waits for the end of the bar */
    reset();
    four(2);
    steps_select(2); steps_play(true); run(6000);           /* into step 2 of 4 */
    steps_select(0);
    CHECK(steps_selected() == 2);
    run(3L * 6000);
    printf("5. pattern change: now pattern %d at step %d\n", steps_selected() + 1, steps_pos() + 1);
    CHECK(steps_selected() == 0 && steps_pos() == 0);

    /* 6. live recording while playing: into the step playing */
    reset();
    p = steps_pattern(4);
    p->len = 4; p->bpm = 120; p->swing = 50;
    for (int i = 0; i < 4; i++) p->s[i] = (step_t){ 48, 0 };
    steps_select(4); steps_play(true); run(64);              /* playing, then Rec: no count-in (step 38) */
    steps_record(true);
    run(6000 + 1000 - 64);                                   /* early in step 2 */
    steps_midi(0x90, 70, 100);
    run(4000);                                               /* late in step 2 */
    steps_midi(0x90, 72, 100);
    printf("6. live: step 2 = %d (%s), step 3 = %d (%s)\n", p->s[1].note, p->s[1].flags ? "on" : "rest", p->s[2].note, p->s[2].flags ? "on" : "rest");
    CHECK(p->s[1].note == 70 && p->s[1].flags && p->s[2].note == 72 && p->s[2].flags);

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
