/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Checks the mod wheel and aftertouch routing of step 7 on a PC.
 *   cc -O2 -I../main expr_test.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/patch.c -lm -o expr_test && ./expr_test */
#include "synth.h"
#include "patch.h"
#include <stdio.h>
#include <math.h>
#define FS 48000
static float L[64], R[64], D[64];
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); fails++; } } while (0)
static void msg(int s, int a, int b) { midi_msg_t m = { 0, (uint8_t)s, (uint8_t)a, (uint8_t)b }; synth_midi(&m); }
static void set(int p, int v) { synth_set_param(p, v); }
static void run(int b) { while (b--) synth_render(L, R, D, 64); }
/* brightness: the share of the sound above ~2 kHz, and the spread of pitch (vibrato) */
static double bright(void)
{
    double a = 0, h = 0; float lp = 0;
    for (int b = 0; b < 375; b++) { synth_render(L, R, D, 64); for (int i = 0; i < 64; i++) { lp += 0.2f * (D[i] - lp); a += D[i] * D[i]; h += (D[i] - lp) * (D[i] - lp); } }
    return sqrt(h / a);
}
static double wobble(void)               /* how far the period (samples between rising crossings) swings */
{
    int lo = 1 << 30, hi = 0; float prev = 0; long n = 0, last = -1;
    for (int b = 0; b < 750; b++) {
        synth_render(L, R, D, 64);
        for (int i = 0; i < 64; i++, n++) {
            if (prev < 0 && D[i] >= 0) {
                if (last >= 0) { int per = (int)(n - last); if (per < lo) lo = per; if (per > hi) hi = per; }
                last = n;
            }
            prev = D[i];
        }
    }
    return hi - lo;
}
static void plain(void)
{
    engine_init(FS);
    set(P_CUTOFF, 50); set(P_RESO, 10); set(P_FENV, 0); set(P_AMP_A, 0); set(P_AMP_S, 127); set(P_MIX, 0);
    set(P_VIB_DEPTH, 0); set(P_LFO_RATE, 96);
    run(2);
}
int main(void)
{
    synth_init(FS); patch_init();
    /* 1. with nothing set, the wheel and aftertouch change nothing but the wheel's vibrato (as before) */
    plain(); msg(0x90, 57, 100); run(20);
    double b0 = bright();
    msg(0xB0, 1, 127); msg(0xD0, 127, 0); run(2);
    double b1 = bright();
    printf("1. routing off: brightness %.3f, with wheel and aftertouch full %.3f\n", b0, b1);
    CHECK(fabs(b1 - b0) < 0.002);
    /* 2. wheel > filter opens it */
    set(P_WHEEL_FILTER, 127); run(2);
    double b2 = bright();
    msg(0xB0, 1, 0); run(2);
    double b3 = bright();
    printf("2. wheel > filter: wheel up %.3f, down %.3f\n", b2, b3);
    CHECK(b2 > b3 * 1.5);
    /* 3. channel aftertouch > filter */
    set(P_WHEEL_FILTER, 0); set(P_AT_FILTER, 127); msg(0xD0, 0, 0); run(2);
    double c0 = bright();
    msg(0xD0, 127, 0); run(2);
    double c1 = bright();
    printf("3. touch > filter (channel): none %.3f, full %.3f\n", c0, c1);
    CHECK(c1 > c0 * 1.5);
    /* 4. polyphonic aftertouch: only the pressed key */
    msg(0xD0, 0, 0); msg(0xB0, 120, 0); run(5);
    msg(0x90, 57, 100); run(20);
    double p0 = bright();
    msg(0xA0, 57, 127); run(2);
    double p1 = bright();
    msg(0xA0, 60, 127); msg(0xA0, 57, 0); run(2);    /* another key's pressure: not this one */
    double p2 = bright();
    printf("4. touch > filter (poly): none %.3f, this key %.3f, another key %.3f\n", p0, p1, p2);
    CHECK(p1 > p0 * 1.5 && fabs(p2 - p0) < 0.01);
    /* 5. touch > vibrato */
    msg(0xB0, 120, 0); set(P_AT_FILTER, 0); set(P_AT_VIB, 127); run(5);
    msg(0x90, 69, 100); run(20);
    double v0 = wobble();
    msg(0xD0, 127, 0); run(2);
    double v1 = wobble();
    printf("5. touch > vibrato: the period swings %.0f samples without, %.0f with\n", v0, v1);
    CHECK(v1 > v0 + 10);
    /* 6. a note-on clears its key's old pressure; all notes off clears the channel's */
    msg(0xB0, 123, 0); run(100);
    msg(0x90, 69, 100); run(20);
    double v2 = wobble();
    printf("6. after all notes off: swing %.0f\n", v2);
    CHECK(v2 <= v0 + 2);
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
