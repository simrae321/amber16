/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Checks the arpeggiator (step 8) on a PC, by what it sends to the engine.
 *   cc -O2 -I../main arp_test.c ../main/arp.c ../main/engine.c ../main/fx.c -lm -o arp_test && ./arp_test */
#include "arp.h"
#include "engine.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#define FS 48000
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); fails++; } } while (0)

typedef struct { long t; uint8_t s, a, b; } ev_t;
static ev_t ev[4096];
static int nev;
static long now;
static void out(uint8_t s, uint8_t a, uint8_t b) { if (nev < 4096) ev[nev++] = (ev_t){ now, s, a, b }; }
static void run(long frames) { for (long f = 0; f < frames; f += 32) { arp_tick(32); now += 32; } }
static void key(int n, int v) { arp_midi(v ? 0x90 : 0x80, (uint8_t)n, (uint8_t)v); }
static void reset(void) { engine_init(FS); arp_init(FS, out); nev = 0; now = 0; }
static void set(int p, int v) { engine_set_param(p, v, false); }
/* the notes started, in order, from event k */
static int ons(int from, int *notes, long *times, int max)
{
    int n = 0;
    for (int i = from; i < nev && n < max; i++)
        if (ev[i].s == 0x90 && ev[i].b) { notes[n] = ev[i].a; times[n] = ev[i].t; n++; }
    return n;
}
static void show(const char *what, const int *n, int k)
{
    printf("%s:", what);
    for (int i = 0; i < k; i++) printf(" %d", n[i]);
    printf("\n");
}
static int same(const int *a, const int *b, int k) { for (int i = 0; i < k; i++) if (a[i] != b[i]) return 0; return 1; }

int main(void)
{
    int n[64]; long t[64];

    /* 1. off: keys pass straight through */
    reset();
    key(60, 100); key(60, 0);
    printf("1. off: %d messages through (note on, note off)\n", nev);
    CHECK(nev == 2 && ev[0].s == 0x90 && ev[1].s == 0x80);

    /* 2. up, 1/16 at 120 BPM: C E G, then again; steps 6000 samples apart; started 15 ms in */
    reset(); set(P_ARP, 22); run(64);
    key(64, 90); key(60, 100); key(67, 80);
    run(FS);
    int k = ons(0, n, t, 64);
    int want_up[] = { 60, 64, 67, 60, 64, 67 };
    show("2. up", n, 6);
    CHECK(k >= 8 && same(n, want_up, 6));
    printf("   steps %ld and %ld samples apart (6000; to the nearest 32-sample block)\n", t[1] - t[0], t[2] - t[1]);
    CHECK(labs(t[1] - t[0] - 6000) <= 32 && labs(t[2] - t[1] - 6000) <= 32 && t[6] - t[0] == 36000);
    CHECK(t[0] - 64 >= 700 && t[0] - 64 <= 760);
    /* note length 50 %: each note ends half a step after it starts */
    long off_t = -1;
    for (int i = 0; i < nev; i++) if (ev[i].s == 0x80 && ev[i].a == 60) { off_t = ev[i].t; break; }
    printf("   first note lasts %ld samples (half a step: 3000)\n", off_t - t[0]);
    CHECK(labs(off_t - t[0] - 3000) <= 32);

    /* 3. the other modes */
    int modes[] = { 43, 64, 107 };
    int want[3][7] = { { 67, 64, 60, 67, 64, 60, 67 }, { 60, 64, 67, 64, 60, 64, 67 }, { 64, 60, 67, 64, 60, 67, 64 } };
    const char *mn[] = { "3. down", "3. up & down", "3. as played" };
    for (int m = 0; m < 3; m++) {
        reset(); set(P_ARP, modes[m]); run(64);
        key(64, 90); key(60, 100); key(67, 80);
        run(FS * 2);
        ons(0, n, t, 64);
        show(mn[m], n, 7);
        CHECK(same(n, want[m], 7));
    }
    /* random: only the chord's notes, and not always the same order */
    reset(); set(P_ARP, 86); run(64);
    key(60, 100); key(64, 100); key(67, 100);
    run(FS * 3);
    k = ons(0, n, t, 64);
    int ok = 1, varied = 0;
    for (int i = 0; i < k; i++) { if (n[i] != 60 && n[i] != 64 && n[i] != 67) ok = 0; if (i && n[i] != n[i - 1]) varied++; }
    printf("3. random: %d notes, all from the chord: %s\n", k, ok ? "yes" : "no");
    CHECK(ok && varied > 5);

    /* 4. octaves: 2 octaves of C E G = 6 steps */
    reset(); set(P_ARP, 22); set(P_ARP_OCT, 32); run(64);
    key(60, 100); key(64, 100); key(67, 100);
    run(FS * 2);
    ons(0, n, t, 64);
    int want_oct[] = { 60, 64, 67, 72, 76, 79, 60 };
    show("4. up, 2 octaves", n, 7);
    CHECK(same(n, want_oct, 7));

    /* 5. letting go stops it; with latch it keeps going, and the next chord replaces the old */
    reset(); set(P_ARP, 22); run(64);
    key(60, 100); key(64, 100); run(FS / 2); key(60, 0); key(64, 0);
    int before = nev; run(FS);
    k = ons(before, n, t, 64);
    printf("5. let go, no latch: %d notes after\n", k);
    CHECK(k == 0);
    set(P_ARP_LATCH, 127);
    key(60, 100); key(64, 100); run(FS / 2); key(60, 0); key(64, 0);
    before = nev; run(FS);
    k = ons(before, n, t, 64);
    printf("5. let go, latch: %d notes after\n", k);
    CHECK(k >= 7);
    key(72, 100); key(72, 0); before = nev; run(FS);
    k = ons(before, n, t, 64);
    show("5. new chord (one key) replaces it", n, 4);
    CHECK(k >= 7 && n[0] == 72 && n[1] == 72);

    /* 6. the pedal holds the chord, and isn't passed to the engine */
    reset(); set(P_ARP, 22); run(64);
    arp_midi(0xB0, 64, 127);
    key(60, 100); key(67, 100); run(FS / 4); key(60, 0); key(67, 0);
    before = nev; run(FS / 2);
    k = ons(before, n, t, 64);
    int pedal_out = 0;
    for (int i = 0; i < nev; i++) if (ev[i].s == 0xB0 && ev[i].a == 64) pedal_out++;
    printf("6. pedal down: %d notes after letting go; pedal messages to the engine: %d\n", k, pedal_out);
    CHECK(k >= 3 && pedal_out == 0);
    arp_midi(0xB0, 64, 0);
    before = nev; run(FS / 2);
    CHECK(ons(before, n, t, 64) == 0);

    /* 7. turned on mid-chord: the held notes stop sounding directly, the arpeggio starts;
     *    turned off: they sound again */
    reset(); run(64);
    key(60, 100); key(64, 90);                               /* playing normally */
    before = nev;
    set(P_ARP, 22); run(FS / 2);
    int offs = 0;
    for (int i = before; i < nev; i++) if (ev[i].s == 0x80 && ev[i].t == ev[before].t) offs++;
    k = ons(before, n, t, 64);
    printf("7. arp on mid-chord: %d direct notes stopped, then %d arpeggio notes\n", offs, k);
    CHECK(offs == 2 && k >= 3);
    before = nev;
    set(P_ARP, 0); run(64);
    k = ons(before, n, t, 64);
    printf("7. arp off mid-chord: %d held notes sound again\n", k);
    CHECK(k == 2);

    /* 8. all notes off clears the chord, even latched */
    reset(); set(P_ARP, 22); set(P_ARP_LATCH, 127); run(64);
    key(60, 100); key(60, 0); run(FS / 2);
    arp_midi(0xB0, 123, 0);
    before = nev; run(FS / 2);
    CHECK(ons(before, n, t, 64) == 0);

    /* 9. tempo: 60 BPM 1/8 = 24000 samples; a triplet 1/8 at 120 = 8000 */
    reset(); set(P_ARP, 22); set(P_ARP_TEMPO, 13); set(P_ARP_DIV, 22); run(64);
    char b[32]; engine_param_text(P_ARP_TEMPO, b, sizeof b);
    key(60, 100); key(64, 100); run(FS * 2);
    ons(0, n, t, 64);
    printf("9. %s, 1/8: steps %ld samples apart\n", b, t[1] - t[0]);
    CHECK(labs(t[1] - t[0] - FS * 60 / arp_bpm_of(13) / 2) <= 32);
    reset(); set(P_ARP, 22); set(P_ARP_DIV, 43); run(64);
    key(60, 100); run(FS);
    ons(0, n, t, 64);
    printf("9. 120 BPM, 1/8 triplet: %ld samples apart (8000)\n", t[1] - t[0]);
    CHECK(t[1] - t[0] == 8000);


    /* 10. MIDI clock (step 9): a tick every 1024 samples (117.2 BPM: whole 32-sample blocks), 1/16 = every 6 ticks */
    reset(); set(P_ARP, 22); run(64);
    for (int i = 0; i < 48; i++) { arp_midi(0xF8, 0, 0); run(1024); }      /* clock running, nothing held */
    int before10 = nev;
    key(60, 100); key(64, 100); key(67, 100);
    for (int i = 0; i < 48; i++) { arp_midi(0xF8, 0, 0); run(1024); }
    k = ons(before10, n, t, 64);
    printf("10. clock 117.2 BPM: %d notes in 2 beats, %ld samples apart; shown as %d.%d BPM, following: %s\n",
           k, t[1] - t[0], arp_clock_bpm10() / 10, arp_clock_bpm10() % 10, arp_following_clock() ? "yes" : "no");
    CHECK(k == 8 && t[1] - t[0] == 6144 && arp_following_clock());
    CHECK(arp_clock_bpm10() == 1172);
    /* the first step waits for the grid: no burst of notes from the idle ticks */
    CHECK(ons(before10, n, t, 1) == 1 && t[0] - ev[before10].t <= 6144);
    /* the clock speeds up to 150 BPM (800 samples a tick): the steps follow */
    for (int i = 0; i < 48; i++) { arp_midi(0xF8, 0, 0); run(800); }
    before10 = nev;
    for (int i = 0; i < 24; i++) { arp_midi(0xF8, 0, 0); run(800); }
    k = ons(before10, n, t, 64);
    printf("10. clock 150 BPM: %d notes a beat, %ld samples apart (4800)\n", k, t[1] - t[0]);
    CHECK(k == 4 && labs(t[1] - t[0] - 4800) <= 32);
    /* Start: the pattern goes back to its first note, on the next tick */
    arp_midi(0xFA, 0, 0);
    before10 = nev;
    for (int i = 0; i < 12; i++) { arp_midi(0xF8, 0, 0); run(800); }
    ons(before10, n, t, 64);
    printf("10. after Start: %d %d (60 64)\n", n[0], n[1]);
    CHECK(n[0] == 60 && n[1] == 64 && t[0] - ev[before10].t <= 800);
    /* the clock stops: within 0.3 s our own tempo (120 BPM here) takes over */
    before10 = nev;
    run(FS);
    k = ons(before10, n, t, 64);
    printf("10. clock stopped: %d notes in the next second, following: %s\n", k, arp_following_clock() ? "yes" : "no");
    CHECK(k >= 5 && !arp_following_clock() && arp_clock_bpm10() == 0);
    /* sync set to own tempo: a clock is shown but not followed */
    set(P_ARP_SYNC, 0); set(P_ARP_TEMPO, 0);                 /* 40 BPM, 1/16 = 18000 samples */
    run(FS);
    before10 = nev;
    for (int i = 0; i < 72; i++) { arp_midi(0xF8, 0, 0); run(1024); }
    k = ons(before10, n, t, 64);
    printf("10. sync off, clock at 117: %d notes in 72000 samples at our 40 BPM; clock shown %d.%d\n", k,
           arp_clock_bpm10() / 10, arp_clock_bpm10() % 10);
    CHECK(k == 4 && !arp_following_clock() && arp_clock_bpm10() == 1172);

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
