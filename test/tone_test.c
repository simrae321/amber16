/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Checks step 19 on a PC: osc 2 sync, ring modulation and drive.
 *   cc -O2 -I../main tone_test.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/patch.c -lm -o tone_test && ./tone_test */
#include "synth.h"
#include "patch.h"
#include "engine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#define FS 48000
#define N 48000
static float L[64], R[64], D[64];
static float buf[N];
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); fails++; } } while (0)
static void msg(int s, int a, int b) { midi_msg_t m = { 0, (uint8_t)s, (uint8_t)a, (uint8_t)b }; synth_midi(&m); }
static void run(int b) { while (b--) synth_render(L, R, D, 64); }
static void set(int p, int v) { synth_set_param(p, v); }
static void grab(void) { for (int b = 0; b < N / 64; b++) { synth_render(L, R, D, 64); memcpy(buf + b * 64, D, sizeof D); } }
static double power_at(double hz)                   /* Goertzel, Hann window: the power near one frequency */
{
    double w = 2 * M_PI * hz / FS, c = 2 * cos(w), s1 = 0, s2 = 0;
    for (int i = 0; i < N; i++) { double h = 0.5 - 0.5 * cos(2 * M_PI * i / (N - 1)); double s0 = buf[i] * h + c * s1 - s2; s2 = s1; s1 = s0; }
    return s1 * s1 + s2 * s2 - c * s1 * s2;
}
static double total(void) { double e = 0; for (int i = 0; i < N; i++) { double h = 0.5 - 0.5 * cos(2 * M_PI * i / (N - 1)); e += buf[i] * buf[i] * h * h; } return e * N / 2; }
/* how much of the sound is NOT at multiples of f0: aliasing and anything else, in dB below the whole */
static double inharmonic_db(double f0)
{
    double all = total(), harm = 0;
    for (double f = 0; f < 20; f += 1) harm += power_at(f);                  /* (a steady offset isn't aliasing) */
    for (double f = f0; f < FS / 2 - 200; f += f0) for (int k = -2; k <= 2; k++) harm += power_at(f + k);   /* (Hann: ±2 bins) */
    double rest = all - harm;
    return 10 * log10((rest > 1e-12 ? rest : 1e-12) / all);
}
static double rms(void) { double e = 0; for (int i = 0; i < N; i++) e += buf[i] * buf[i]; return sqrt(e / N); }
static void clean(void)
{
    engine_init(FS);
    set(P_AMP_A, 0); set(P_AMP_S, 127); set(P_AMP_R, 0); set(P_FENV, 0); set(P_KEYTRACK, 0); set(P_VEL_FILTER, 0);
    set(P_CUTOFF, 127); set(P_RESO, 0); set(P_LFO_FILTER, 0); set(P_VEL_AMP, 0); set(P_CHORUS, 0); set(P_DLY_LEVEL, 0); set(P_REV_LEVEL, 0);
    set(P_DETUNE, 0); set(P_VIB_DEPTH, 0); set(P_WHEEL_FILTER, 0); set(P_WHEEL_WAH, 0);
    run(2);
}

int main(void)
{
    synth_init(FS);
    patch_init();
    char t[32];

    /* 1. sync: osc 2 (heard alone) a fifth and a bit above osc 1 still repeats at osc 1's pitch;
     *    swept up to two octaves above, it stays clean (little aliasing) */
    clean();
    set(P_MIX, 127); set(P_OSC2_WAVE, 0); set(P_SYNC, 127);
    set(P_MOD1_SRC, MS_WHEEL); set(P_MOD1_DST, MD_OSC2); set(P_MOD1_AMT, 127);   /* wheel: osc 2 up 12 */
    msg(0x90, 57, 100); msg(0xB0, 1, 80); run(20); grab();
    double ih = inharmonic_db(220.0);
    double f0 = power_at(220.0), f1 = power_at(220.0 * 1.5);
    printf("1. sync, osc 2 a bit over a fifth up, A3: %.0f dB of the sound off the 220 Hz harmonics\n", ih);
    CHECK(ih < -40.0);
    (void)f0; (void)f1;
    msg(0xB0, 1, 0); msg(0x80, 57, 0); run(10);
    /* the same, high up (A5, osc 2 swept), with and without the smoothing at the restart */
    double ih_hi[3];
    const int wv[3] = { 0, 64, 127 };
    for (int k = 0; k < 3; k++) {
        set(P_OSC2_WAVE, wv[k]); run(1);
        msg(0x90, 81, 100); msg(0xB0, 1, 110); run(20); grab();
        ih_hi[k] = inharmonic_db(880.0);
        msg(0xB0, 1, 0); msg(0x80, 81, 0); run(10);
    }
    printf("   at A5, osc 2 near an octave up: saw %.0f dB, pulse %.0f dB, triangle %.0f dB off the harmonics\n", ih_hi[0], ih_hi[1], ih_hi[2]);
    CHECK(ih_hi[0] < -30 && ih_hi[1] < -30 && ih_hi[2] < -30);

    /* 2. sync off: osc 2 back to its own pitch (the old sound) */
    set(P_OSC2_WAVE, 0); set(P_SYNC, 0); run(1);
    msg(0x90, 57, 100); msg(0xB0, 1, 127); run(20); grab();
    double p440 = power_at(440.0), p220 = power_at(220.0);
    printf("2. sync off, osc 2 an octave up: 440 Hz %.0f dB above 220 Hz\n", 10 * log10(p440 / (p220 + 1e-20)));
    CHECK(p440 > 1000 * p220);
    msg(0xB0, 1, 0); msg(0x80, 57, 0); run(10);

    /* 3. ring mod: two sines... (triangles) at 220 and 330 Hz make 110 and 550 Hz */
    clean();
    set(P_OSC1_WAVE, 127); set(P_OSC2_WAVE, 127); set(P_MIX, 64); set(P_RING, 127);
    set(P_MOD1_SRC, MS_WHEEL); set(P_MOD1_DST, MD_OSC2); set(P_MOD1_AMT, 64 + (int)lrint(63 * sqrt(7.0195 / 12.0)));
    msg(0x90, 57, 100); msg(0xB0, 1, 127); run(20); grab();
    double r110 = power_at(110.0), r550 = power_at(550.0), r220 = power_at(220.0);
    engine_param_text(P_RING, t, sizeof t);
    printf("3. ring mod %s, 220 + 330 Hz: 110 Hz %.0f dB, 550 Hz %.0f dB against 220 Hz\n", t,
           10 * log10(r110 / r220), 10 * log10(r550 / r220));
    CHECK(r110 > 0.05 * r220 && r550 > 0.05 * r220);
    set(P_RING, 0); run(1); grab();
    double r110off = power_at(110.0);
    printf("   ring mod off: 110 Hz %.0f dB against 220 Hz\n", 10 * log10(r110off / r220));
    CHECK(r110off < 0.001 * r220);
    msg(0xB0, 1, 0); msg(0x80, 57, 0); run(10);

    /* 4. drive: loudness stays within a few dB from off to full; the edge grows; never over full scale */
    for (int ty = 0; ty < 2; ty++) {
        clean();
        set(P_CUTOFF, 70); set(P_RESO, 40); set(P_DRIVE_TYPE, ty ? 127 : 0);
        double r0 = 0, lo = 1e9, hi = 0, h3[5];
        int k = 0;
        printf("4. drive %s:", ty ? "hard" : "warm");
        for (int d = 0; d <= 127; d += 31, k++) {
            set(P_DRIVE, d > 127 ? 127 : d); run(1);
            msg(0x90, 45, 100); msg(0x90, 52, 100); msg(0x90, 57, 100); run(20); grab();
            msg(0x80, 45, 0); msg(0x80, 52, 0); msg(0x80, 57, 0); run(10);
            double r = rms();
            if (!d) r0 = r;
            double db = 20 * log10(r / r0);
            if (db < lo) lo = db; if (db > hi) hi = db;
            engine_param_text(P_DRIVE, t, sizeof t);
            float pk = 0; for (int i = 0; i < N; i++) if (fabsf(buf[i]) > pk) pk = fabsf(buf[i]);
            h3[k] = pk;
            printf("  %s %+.1f dB", t, db);
        }
        printf("\n");
        CHECK(lo > -4.5 && hi < 4.5);
        for (int i = 0; i < k; i++) CHECK(h3[i] <= 1.0f);
    }

    /* 5. drive adds harmonics: a single sine-like triangle through warm drive */
    clean();
    set(P_OSC1_WAVE, 127); set(P_MIX, 0);
    msg(0x90, 57, 100); run(20); grab();
    double h3_off = power_at(660.0) / power_at(220.0);
    set(P_DRIVE, 127); run(5); grab();
    double h3_on = power_at(660.0) / power_at(220.0);
    printf("5. triangle at 220 Hz, third harmonic: %.0f dB without drive, %.0f dB with it full\n", 10 * log10(h3_off), 10 * log10(h3_on));
    CHECK(h3_on > 2 * h3_off);
    msg(0x80, 57, 0); run(10);

    /* 6. through the matrix: velocity > drive and mod wheel > ring */
    clean();
    set(P_OSC1_WAVE, 127); set(P_OSC2_WAVE, 127); set(P_MIX, 0);
    set(P_MOD1_SRC, MS_VEL); set(P_MOD1_DST, MD_DRIVE); set(P_MOD1_AMT, 127);
    msg(0x90, 57, 20); run(20); grab(); double soft = power_at(660.0) / power_at(220.0); msg(0x80, 57, 0); run(10);
    msg(0x90, 57, 127); run(20); grab(); double hard = power_at(660.0) / power_at(220.0); msg(0x80, 57, 0); run(10);
    printf("6. velocity > drive: third harmonic %.0f dB played softly, %.0f dB hard\n", 10 * log10(soft), 10 * log10(hard));
    CHECK(hard > 4 * soft);

    /* 7. everything on, 16 voices, resonance up, random matrix: no bad numbers, never over full scale */
    clean();
    patch_load(25);
    set(P_SYNC, 127); set(P_RING, 127); set(P_DRIVE, 127); set(P_RESO, 127);
    srand(3);
    float peak = 0; bool ok = true;
    for (int round = 0; round < 20; round++) {
        set(P_DRIVE_TYPE, round & 1 ? 127 : 0);
        for (int i = 0; i < MOD_SLOTS; i++) { set(P_MOD_SRC(i), 1 + rand() % (MS_COUNT - 1)); set(P_MOD_DST(i), 1 + rand() % (MD_COUNT - 1)); set(P_MOD_AMT(i), rand() % 2 ? 0 : 127); }
        for (int i = 0; i < 16; i++) msg(0x90, 30 + i * 4, 1 + rand() % 127);
        msg(0xB0, 1, rand() % 128);
        for (int b = 0; b < 150; b++) {
            synth_render(L, R, D, 64);
            for (int i = 0; i < 64; i++) { if (!isfinite(L[i])) ok = false; if (fabsf(L[i]) > peak) peak = fabsf(L[i]); }
        }
        msg(0xB0, 123, 0);
    }
    printf("7. sync, ring and drive all full with random routes: %s, peak %.3f\n", ok ? "all numbers" : "NOT A NUMBER", peak);
    CHECK(ok && peak <= 1.0f);

    /* 8. the new sounds */
    for (int s = 30; s < 32; s++) {
        engine_init(FS); patch_load(s); run(4);
        CHECK(patch_used(s) && patch_factory(s));
        msg(0x90, 48, 100); msg(0x90, 55, 90);
        double e = 0; float pk = 0;
        for (int b = 0; b < 1500; b++) { synth_render(L, R, D, 64); for (int i = 0; i < 64; i++) { e += L[i] * L[i]; if (fabsf(L[i]) > pk) pk = fabsf(L[i]); } }
        msg(0x80, 48, 0); msg(0x80, 55, 0); run(1000);
        printf("8. %2d %-14s rms %.3f peak %.3f\n", s + 1, patch_name(s), sqrt(e / (1500 * 64.0)), pk);
        CHECK(e > 1.0 && pk <= 1.0f);
    }

    /* 9. the cost: Wobble, 16 voices, plain and with sync + ring + drive */
    for (int k = 0; k < 2; k++) {
        clean(); patch_load(7);
        if (k) { set(P_SYNC, 127); set(P_RING, 80); set(P_DRIVE, 80); }
        run(2);
        for (int i = 0; i < 16; i++) msg(0x90, 40 + i * 3, 100);
        clock_t c0 = clock();
        run(7500);
        printf("9. Wobble, 16 voices, %s: %.2f %% of real time on this PC\n", k ? "sync + ring + drive" : "plain              ",
               (double)(clock() - c0) / CLOCKS_PER_SEC * 10);
        msg(0xB0, 123, 0); run(10);
    }

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
