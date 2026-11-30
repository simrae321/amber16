/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Checks LFO 2 and the modulation matrix (step 18) on a PC.
 *   cc -O2 -I../main mod_test.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/patch.c -lm -o mod_test && ./mod_test */
#include "synth.h"
#include "patch.h"
#include "engine.h"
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
static void run(int b) { while (b--) synth_render(L, R, D, 64); }
static void set(int p, int v) { synth_set_param(p, v); }
static float fc(void) { engine_live_t l; engine_live(&l); return l.fc; }
/* the raw amount for a fraction of the full amount (it goes as the square) */
static int amt(float f) { float s = sqrtf(fabsf(f)); return (int)lrintf(64.0f + (f < 0 ? -63.0f : 63.0f) * s); }
static float amt_of(int raw) { float a = (raw - 64) / 63.0f; return a * fabsf(a); }
static void route(int i, int src, int dst, int raw) { set(P_MOD_SRC(i), src); set(P_MOD_DST(i), dst); set(P_MOD_AMT(i), raw); }
static void clean(void)
{
    engine_init(FS);
    set(P_AMP_A, 0); set(P_AMP_S, 127); set(P_AMP_R, 0); set(P_FENV, 0); set(P_KEYTRACK, 0); set(P_VEL_FILTER, 0);
    set(P_CUTOFF, 64); set(P_LFO_FILTER, 0); set(P_VEL_AMP, 0);
    for (int i = 0; i < MOD_SLOTS; i++) route(i, 0, 0, 64);
    run(2);
}
static int hz(int blocks)                  /* rising zero crossings, per second */
{
    int z = 0; float prev = 0;
    for (int b = 0; b < blocks; b++) { synth_render(L, R, D, 64); for (int i = 0; i < 64; i++) { if (prev < 0 && D[i] >= 0) z++; prev = D[i]; } }
    return (int)lrint(z * 750.0 / blocks);
}

int main(void)
{
    synth_init(FS);
    patch_init();
    char t[40];

    /* 1. nothing routed: the matrix costs nothing and changes nothing (the factory sounds are
     *    compared sample by sample with step 17 elsewhere); the text */
    clean();
    float base = engine_base_cutoff();
    msg(0x90, 60, 100); run(10);
    printf("1. no routes: cutoff %.0f Hz (knob %.0f)\n", fc(), base);
    CHECK(fabsf(fc() - base) < 0.01f * base);
    msg(0x80, 60, 0); run(10);
    engine_param_text(P_MOD1_AMT, t, sizeof t); CHECK(!strcmp(t, "0"));

    /* 2. velocity > cutoff: +2 octaves at full velocity */
    clean();
    route(0, MS_VEL, MD_CUTOFF, amt(2.0f / 6.0f)); run(1);
    engine_param_text(P_MOD1_AMT, t, sizeof t);
    float want = 6.0f * amt_of(amt(2.0f / 6.0f));
    msg(0x90, 60, 127); run(4); float f127 = fc(); msg(0x80, 60, 0); run(4);
    msg(0x90, 60, 32); run(4); float f32 = fc(); msg(0x80, 60, 0); run(4);
    printf("2. velocity > cutoff (%s): vel 127 %.2f oct up, vel 32 %.2f oct\n", t, log2f(f127 / base), log2f(f32 / base));
    CHECK(fabsf(log2f(f127 / base) - want) < 0.01f);
    CHECK(fabsf(log2f(f32 / base) - want * 32.0f / 127.0f) < 0.01f);

    /* 3. key > cutoff: C7 is +1 (three octaves above C4), C1 -1 */
    clean();
    route(0, MS_KEY, MD_CUTOFF, amt(-0.5f)); run(1);                 /* -3 octaves at the top */
    msg(0x90, 96, 100); run(4); float fk = fc(); msg(0x80, 96, 0); run(4);
    printf("3. key > cutoff -50 %%: C7 %.2f oct\n", log2f(fk / base));
    CHECK(fabsf(log2f(fk / base) - 6.0f * amt_of(amt(-0.5f))) < 0.01f);

    /* 4. LFO 2: a sine at 2 Hz on the cutoff, ±1 octave: its swing and its rate */
    clean();
    set(P_LFO2_RATE, 0); run(1);
    int r2 = 0;                                                     /* find the raw rate nearest 2 Hz */
    for (int r = 0; r < 128; r++) { set(P_LFO2_RATE, r); run(1); engine_param_text(P_LFO2_RATE, t, sizeof t);
        if (fabs(atof(t) - 2.0) < 0.07) { r2 = r; break; } }
    engine_param_text(P_LFO2_RATE, t, sizeof t);
    route(0, MS_LFO2, MD_CUTOFF, amt(1.0f / 6.0f)); run(1);
    msg(0x90, 60, 100);
    float lo = 1e9f, hi = 0; int ups = 0; float prev = 0;
    for (int b = 0; b < 1500; b++) {                                /* 2 s */
        run(1); float o = log2f(fc() / base);
        if (o < lo) lo = o; if (o > hi) hi = o;
        if (prev < 0 && o >= 0) ups++;
        prev = o;
    }
    msg(0x80, 60, 0); run(4);
    printf("4. LFO 2 sine at %s (raw %d) > cutoff: %.2f..%+.2f oct, %d cycles in 2 s\n", t, r2, lo, hi, ups);
    CHECK(hi > 0.95f * 6.0f * amt_of(amt(1.0f / 6.0f)) && lo < -0.95f * 6.0f * amt_of(amt(1.0f / 6.0f)));
    CHECK(ups >= 3 && ups <= 5);

    /* 5. "each note": a saw up starts at the bottom on every note; free: wherever it's got to */
    clean();
    set(P_LFO2_RATE, 30); set(P_LFO2_SHAPE, 37); set(P_LFO2_SYNC, 127);   /* saw up */
    route(0, MS_LFO2, MD_CUTOFF, amt(1.0f / 6.0f)); run(1);
    engine_param_text(P_LFO2_SHAPE, t, sizeof t);
    float st[3];
    for (int i = 0; i < 3; i++) { msg(0x90, 60, 100); run(1); st[i] = log2f(fc() / base); msg(0x80, 60, 0); run(97 + i * 13); }
    printf("5. %s, each note: starts at %.2f %.2f %.2f oct\n", t, st[0], st[1], st[2]);
    CHECK(fabsf(st[0] + 1.0f) < 0.05f && fabsf(st[1] + 1.0f) < 0.05f && fabsf(st[2] + 1.0f) < 0.05f);
    set(P_LFO2_SYNC, 0); run(1);
    for (int i = 0; i < 3; i++) { msg(0x90, 60, 100); run(1); st[i] = log2f(fc() / base); msg(0x80, 60, 0); run(97 + i * 13); }
    printf("   free: starts at %.2f %.2f %.2f oct\n", st[0], st[1], st[2]);
    CHECK(fabsf(st[1] - st[0]) > 0.05f || fabsf(st[2] - st[1]) > 0.05f);

    /* 6. fade-in: the LFO's swing grows over the fade time */
    clean();
    set(P_LFO2_RATE, 100); set(P_LFO2_SYNC, 127); set(P_LFO2_FADE, 66);    /* 6 * (66/127)^2 = 1.6 s */
    route(0, MS_LFO2, MD_CUTOFF, amt(1.0f / 6.0f)); run(1);
    engine_param_text(P_LFO2_FADE, t, sizeof t);
    msg(0x90, 60, 100);
    float sw[4] = { 0 };
    for (int q = 0; q < 4; q++) for (int b = 0; b < 750; b++) { run(1); float o = fabsf(log2f(fc() / base)); if (o > sw[q]) sw[q] = o; }
    msg(0x80, 60, 0); run(4);
    printf("6. fade-in %s: largest swing in each second %.2f %.2f %.2f %.2f oct\n", t, sw[0], sw[1], sw[2], sw[3]);
    CHECK(sw[0] < 0.75f && sw[1] > 0.9f && sw[3] > 0.95f);

    /* 7. random: each note its own */
    clean();
    route(0, MS_RANDOM, MD_CUTOFF, amt(1.0f / 6.0f)); run(1);
    float rv[4];
    for (int i = 0; i < 4; i++) { msg(0x90, 60, 100); run(2); rv[i] = log2f(fc() / base); msg(0x80, 60, 0); run(4); }
    printf("7. random > cutoff: %.2f %.2f %.2f %.2f oct\n", rv[0], rv[1], rv[2], rv[3]);
    CHECK(fabsf(rv[0] - rv[1]) > 0.01f && fabsf(rv[1] - rv[2]) > 0.01f && fabsf(rv[0]) <= 1.0f);

    /* 8. mod wheel > pitch +12 semitones: A3 becomes A4 */
    clean();
    set(P_OSC1_WAVE, 0); set(P_MIX, 0); set(P_CUTOFF, 127);
    route(0, MS_WHEEL, MD_PITCH, 127); run(1);
    msg(0x90, 57, 100); run(10);
    int h0 = hz(750);
    msg(0xB0, 1, 127); run(10);
    int h1 = hz(750);
    msg(0xB0, 1, 0); msg(0x80, 57, 0); run(10);
    printf("8. mod wheel > pitch +12: %d Hz, then %d Hz\n", h0, h1);
    CHECK(abs(h0 - 220) <= 2 && abs(h1 - 440) <= 3);

    /* 9. osc 2 pitch only: osc 1 stays put (mix all osc 1) */
    route(0, MS_WHEEL, MD_OSC2, 127); run(1);
    msg(0x90, 57, 100); msg(0xB0, 1, 127); run(10);
    int h2 = hz(750);
    msg(0xB0, 1, 0); msg(0x80, 57, 0); run(10);
    printf("9. mod wheel > osc 2 pitch, hearing osc 1: %d Hz\n", h2);
    CHECK(abs(h2 - 220) <= 2);

    /* 10. LFO 2 square on the level: a gate, without clicks */
    clean();
    set(P_OSC1_WAVE, 127); set(P_MIX, 0); set(P_CUTOFF, 127); set(P_LFO2_SHAPE, 74); set(P_LFO2_SYNC, 127);
    set(P_LFO2_RATE, 104);
    route(0, MS_LFO2, MD_LEVEL, 127); run(1);                      /* triangle osc, level 0..2 */
    msg(0x90, 69, 100); run(20);
    double on = 0, off = 0; int non = 0, noff = 0; float jump = 0, last = 0;
    for (int b = 0; b < 750; b++) {
        synth_render(L, R, D, 64);
        for (int i = 0; i < 64; i++) { float j = fabsf(D[i] - last); if (j > jump) jump = j; last = D[i]; }
        double e = 0; for (int i = 0; i < 64; i++) e += D[i] * D[i];
        if (e > 1e-3) { on += e; non++; } else { off += e; noff++; }
    }
    msg(0x80, 69, 0); run(10);
    printf("10. square LFO 2 > level: %d loud blocks, %d near silent; largest step %.3f\n", non, noff, jump);
    CHECK(non > 250 && noff > 250 && jump < 0.15f);

    /* 11. everything at once, at the extremes, 16 voices: never a NaN, never over full scale */
    clean();
    patch_load(25);                                                 /* Super Saw */
    srand(7);
    float peak = 0; bool ok = true;
    for (int round = 0; round < 40; round++) {
        for (int i = 0; i < MOD_SLOTS; i++) route(i, 1 + rand() % (MS_COUNT - 1), 1 + rand() % (MD_COUNT - 1), rand() % 2 ? 0 : 127);
        set(P_LFO2_SHAPE, rand() % 128); set(P_LFO2_RATE, rand() % 128); set(P_RESO, 127);
        for (int i = 0; i < 16; i++) msg(0x90, 30 + i * 4, 1 + rand() % 127);
        msg(0xB0, 1, rand() % 128); msg(0xD0, rand() % 128, 0); msg(0xE0, 0, rand() % 128);
        for (int b = 0; b < 150; b++) {
            synth_render(L, R, D, 64);
            for (int i = 0; i < 64; i++) { if (!isfinite(L[i]) || !isfinite(R[i])) ok = false; if (fabsf(L[i]) > peak) peak = fabsf(L[i]); }
        }
        msg(0xB0, 123, 0);
    }
    printf("11. 40 rounds of random routes at full amounts: %s, peak %.3f\n", ok ? "all numbers" : "NOT A NUMBER", peak);
    CHECK(ok && peak <= 1.0f);
    msg(0xE0, 0, 64); msg(0xD0, 0, 0); msg(0xB0, 1, 0);

    /* 12. the new factory sounds load, sound and come back from a card backup exactly */
    const int slots[4] = { 26, 27, 28, 29 };
    for (int k = 0; k < 4; k++) {
        engine_init(FS); patch_load(slots[k]); run(4);
        CHECK(patch_used(slots[k]) && patch_factory(slots[k]));
        msg(0x90, 60, 100); msg(0x90, 64, 90); msg(0x90, 67, 80);
        double e = 0; float pk = 0;
        for (int b = 0; b < 1500; b++) { synth_render(L, R, D, 64); for (int i = 0; i < 64; i++) { e += L[i] * L[i]; if (fabsf(L[i]) > pk) pk = fabsf(L[i]); } }
        msg(0x80, 60, 0); msg(0x80, 64, 0); msg(0x80, 67, 0); run(1500);
        printf("12. %2d %-13s rms %.3f peak %.3f\n", slots[k] + 1, patch_name(slots[k]), sqrt(e / (1500 * 64.0)), pk);
        CHECK(e > 1.0 && pk <= 1.0f);
    }
    {
        char m[96];
        CHECK(patch_export("/tmp/mod_backup.txt", m, sizeof m) > 0);
        uint8_t before[P_COUNT];
        patch_load(28); run(4);
        for (int p = 0; p < P_COUNT; p++) before[p] = (uint8_t)engine_param_value(p);
        patch_factory_restore(28);
        CHECK(patch_import("/tmp/mod_backup.txt", m, sizeof m) > 0);
        patch_load(28); run(4);
        int diff = 0;
        for (int p = 0; p < P_COUNT; p++) if (p != P_VOLUME && engine_param_value(p) != before[p]) diff++;
        printf("    Drift Pad through a card backup: %d settings differ\n", diff);
        CHECK(diff == 0);
    }

    /* 13. the cost: 16 voices with six routes and LFO 2 */
    for (int k = 0; k < 2; k++) {
        clean(); patch_load(7);
        if (k) {
            set(P_LFO2_RATE, 90);
            route(0, MS_LFO2, MD_CUTOFF, 90); route(1, MS_LFO2, MD_PITCH, 70); route(2, MS_VEL, MD_LEVEL, 90);
            route(3, MS_RANDOM, MD_PW, 90); route(4, MS_KEY, MD_RESO, 80); route(5, MS_WHEEL, MD_LFO2_RATE, 90);
        }
        run(2);
        for (int i = 0; i < 16; i++) msg(0x90, 40 + i * 3, 100);
        clock_t c0 = clock();
        run(7500);
        double sec = (double)(clock() - c0) / CLOCKS_PER_SEC;
        printf("13. Wobble, 16 voices, %s: %.2f %% of real time on this PC\n", k ? "6 routes " : "no routes", sec * 10);
        msg(0xB0, 123, 0); run(10);
    }

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
