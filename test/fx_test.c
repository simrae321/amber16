/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Checks the effects (step 5) on a PC.
 *   cc -O2 -I../main fx_test.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/patch.c -lm -o fx_test && ./fx_test */
#include "synth.h"
#include "patch.h"
#include "fx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#define FS 48000
static float L[64], R[64], D[64];
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); fails++; } } while (0)
static void msg(int s, int a, int b) { midi_msg_t m = { 0, (uint8_t)s, (uint8_t)a, (uint8_t)b }; synth_midi(&m); }
static void set(int p, int v) { synth_set_param(p, v); }

/* run some blocks: peak, the largest jump between samples, and whether the sides differ */
typedef struct { float peak, jump, diff; double rms; } st_t;
static float lastL, lastR;
static st_t run(int blocks)
{
    st_t s = { 0 };
    double acc = 0;
    for (int b = 0; b < blocks; b++) {
        synth_render(L, R, D, 64);
        for (int i = 0; i < 64; i++) {
            if (!isfinite(L[i]) || !isfinite(R[i])) { printf("not a number\n"); fails++; return s; }
            float a = fabsf(L[i]) > fabsf(R[i]) ? fabsf(L[i]) : fabsf(R[i]);
            if (a > s.peak) s.peak = a;
            float j = fabsf(L[i] - lastL); if (j > s.jump) s.jump = j;
            j = fabsf(R[i] - lastR); if (j > s.jump) s.jump = j;
            lastL = L[i]; lastR = R[i];
            float d = fabsf(L[i] - R[i]); if (d > s.diff) s.diff = d;
            acc += 0.5 * (L[i] * L[i] + R[i] * R[i]);
        }
    }
    s.rms = sqrt(acc / (blocks * 64.0));
    return s;
}
static double db(double x) { return 20 * log10(x > 1e-12 ? x : 1e-12); }

static void all_off(void)
{
    set(P_CHORUS, 0); set(P_DLY_LEVEL, 0); set(P_REV_LEVEL, 0);
}

int main(void)
{
    synth_init(FS);
    patch_init();
    printf("memory: %s\n", fx_memory());
    char t[32];

    /* 1. off: both sides the same as the dry sound */
    all_off(); run(2);
    msg(0x90, 60, 100);
    st_t s = run(200);
    printf("1. effects off: sides differ by %.6f\n", s.diff);
    CHECK(s.diff == 0.0f);
    msg(0xB0, 120, 0); run(50);

    /* 2. chorus: the sides differ, no clicks when it's turned on mid-note */
    msg(0x90, 60, 100); run(100);
    st_t a = run(100);
    set(P_CHORUS, 127);
    st_t b = run(400);
    printf("2. chorus: sides differ by %.3f; biggest step %.3f (dry %.3f)\n", b.diff, b.jump, a.jump);
    CHECK(b.diff > 0.05f);
    CHECK(b.jump < a.jump * 1.6f + 0.02f);
    msg(0xB0, 120, 0); all_off(); run(200);

    /* 3. reverb time: an impulse-like pluck, decay rate measured on the tail */
    int times[] = { 60, 95 };
    for (int k = 0; k < 2; k++) {
        all_off(); set(P_REV_TIME, times[k]); set(P_REV_TONE, 127); set(P_REV_LEVEL, 127);
        set(P_AMP_A, 0); set(P_AMP_D, 20); set(P_AMP_S, 0); set(P_AMP_R, 0);
        run(10);
        msg(0x90, 72, 127); run(3); msg(0x80, 72, 0);
        run(300);                                              /* 0.4 s: let it diffuse */
        double r1 = run(375).rms;                              /* 0.5 s */
        run(375);
        double r2 = run(375).rms;                              /* 1 s later */
        double slope = db(r2) - db(r1);                        /* dB per second */
        double rt60 = -60.0 / slope;
        engine_param_text(P_REV_TIME, t, sizeof t);
        printf("3. reverb set to %s: measured RT60 %.2f s\n", t, rt60);
        double want = k == 0 ? 1.57 : 4.13;
        CHECK(rt60 > want * 0.6 && rt60 < want * 1.5);
        msg(0xB0, 120, 0); set(P_REV_LEVEL, 0); run(5000);
    }
    engine_init(FS);                                            /* the starting sound again */
    patch_load(0); all_off(); run(10);

    /* 4. delay: the first echo arrives on time */
    set(P_DLY_TIME, 64); set(P_DLY_FB, 0); set(P_DLY_LEVEL, 127);   /* 20 ms * 75^(64/127) */
    run(400);                                                   /* let the time glide there */
    engine_param_text(P_DLY_TIME, t, sizeof t);
    float want_s = 0.02f * powf(75.0f, 64.0f / 127.0f);
    set(P_AMP_A, 0); set(P_AMP_D, 0); set(P_AMP_S, 0); set(P_AMP_R, 0);
    run(2);
    msg(0x90, 72, 127);
    int found = -1; long n = 0; float base = 0;
    for (int bl = 0; bl < 1500 && found < 0; bl++) {
        synth_render(L, R, D, 64);
        for (int i = 0; i < 64; i++, n++) {
            if (n < 400) { if (fabsf(D[i]) > base) base = fabsf(D[i]); continue; }
            if (n == 64) msg(0x80, 72, 0);                        /* a 1.3 ms blip */
            if (n > 4800 && found < 0 && fabsf(L[i]) > 0.3f * base) found = (int)n;
        }
    }
    printf("4. delay set to %s: echo after %.1f ms\n", t, found * 1000.0 / FS);
    CHECK(found > 0 && fabs(found / (double)FS - want_s) < 0.004);
    run(1500);

    /* 5. everything flat out, 16 voices, 20 s, then quiet: never over full scale, and it dies away */
    set(P_CHORUS, 127); set(P_DLY_FB, 127); set(P_DLY_LEVEL, 127); set(P_REV_TIME, 127); set(P_REV_LEVEL, 127);
    set(P_AMP_A, 10); set(P_AMP_D, 70); set(P_AMP_S, 100); set(P_AMP_R, 60); set(P_RESO, 127);
    for (int i = 0; i < 16; i++) msg(0x90, 40 + i * 3, 127);
    s = run(15000);
    for (int i = 0; i < 16; i++) msg(0x80, 40 + i * 3, 0);
    st_t q1 = run(750), q2;
    for (int i = 0; i < 40; i++) q2 = run(750);
    printf("5. all at maximum: peak %.3f; after 1 s %.1f dB, after 41 s %.1f dB\n", s.peak, db(q1.rms), db(q2.rms));
    CHECK(s.peak <= 1.0f);
    CHECK(db(q2.rms) < db(q1.rms) - 20);

    /* 6. moving the delay time while it echoes: glides, no clicks */
    engine_init(FS); patch_load(0); run(10);
    set(P_DLY_LEVEL, 127); set(P_DLY_FB, 90); set(P_DLY_TIME, 80); run(400);
    msg(0x90, 60, 90); run(300);
    a = run(200);
    for (int v = 80; v <= 120; v += 4) { set(P_DLY_TIME, v); b = run(20); if (b.jump > a.jump) a.jump = b.jump; }
    printf("6. delay time swept while echoing: biggest step %.3f\n", a.jump);
    CHECK(a.jump < 0.5f);
    msg(0xB0, 120, 0); run(100);

    /* 7. changing patch while a tail rings: no step */
    patch_load(2); run(10);                                      /* Soft Pad: chorus, delay, reverb */
    msg(0x90, 60, 100); msg(0x90, 64, 100); run(400); msg(0x80, 60, 0); msg(0x80, 64, 0);
    a = run(50);
    patch_load(1);                                               /* Fat Bass: all off */
    b = run(200);
    printf("7. Soft Pad's tail across a patch change: biggest step %.3f (before %.3f)\n", b.jump, a.jump);
    CHECK(b.jump < a.jump * 1.6f + 0.02f);

    /* 8. the cost: 16 voices with and without the effects */
    for (int k = 0; k < 2; k++) {
        engine_init(FS); patch_load(7);                          /* Wobble */
        if (k) { set(P_CHORUS, 80); set(P_DLY_LEVEL, 80); set(P_REV_LEVEL, 80); }
        else all_off();
        run(10);
        for (int i = 0; i < 16; i++) msg(0x90, 40 + i * 3, 100);
        clock_t c0 = clock();
        run(7500);                                               /* 10 s */
        double sec = (double)(clock() - c0) / CLOCKS_PER_SEC;
        printf("8. Wobble, 16 voices, effects %s: %.2f %% of real time on this PC\n", k ? "on " : "off", sec * 10);
        for (int i = 0; i < 16; i++) msg(0x80, 40 + i * 3, 0);
    }
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
