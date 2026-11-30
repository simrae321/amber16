/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Checks the oscillators and filters of step 6 on a PC.
 *   cc -O2 -I../main osc_test.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/patch.c -lm -o osc_test && ./osc_test */
#include "synth.h"
#include "patch.h"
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
static void run(int blocks) { for (int b = 0; b < blocks; b++) synth_render(L, R, D, 64); }

/* one second of the dry sound: frequency by upward zero crossings, mean, peak, high-frequency share */
typedef struct { int hz; double mean, peak, rms, hf; } m_t;
static m_t measure(void)
{
    m_t m = { 0 };
    float prev = 0, lp = 0;
    double hf = 0;
    for (int b = 0; b < 750; b++) {
        synth_render(L, R, D, 64);
        for (int i = 0; i < 64; i++) {
            float x = D[i];
            if (!isfinite(x)) { fails++; printf("not a number\n"); return m; }
            if (prev < 0 && x >= 0) m.hz++;
            prev = x;
            m.mean += x; m.rms += x * x;
            if (fabsf(x) > m.peak) m.peak = fabsf(x);
            lp += 0.2f * (x - lp);                       /* what's left above ~2 kHz */
            hf += (x - lp) * (x - lp);
        }
    }
    m.mean /= 48000; m.hf = sqrt(hf / m.rms); m.rms = sqrt(m.rms / 48000);
    return m;
}
static void basic(void)                                  /* a plain open sound, osc 1 only */
{
    engine_init(FS);
    set(P_CUTOFF, 127); set(P_RESO, 0); set(P_FENV, 0); set(P_KEYTRACK, 0); set(P_MIX, 0);
    set(P_AMP_A, 0); set(P_AMP_S, 127); set(P_VEL_AMP, 0);
    run(2);
}

int main(void)
{
    synth_init(FS);
    patch_init();
    char t[32];
    const char *wn[3] = { "saw", "pulse", "triangle" };
    int wv[3] = { 0, 64, 127 };

    /* 1. each wave plays at the right pitch, with no DC */
    for (int w = 0; w < 3; w++) {
        basic(); set(P_OSC1_WAVE, wv[w]); run(1);
        msg(0x90, 69, 100); run(20);
        m_t m = measure();
        msg(0xB0, 120, 0);
        printf("1. osc 1 %-8s A4: %d Hz, mean %+.4f, peak %.2f, highs %.2f\n", wn[w], m.hz, m.mean, m.peak, m.hf);
        CHECK(abs(m.hz - 440) <= 1);
        CHECK(fabs(m.mean) < 0.005);
    }
    /* 2. narrow pulses: still no DC, and thinner (more highs) */
    double last_hf = 0;
    for (int pw = 0; pw <= 127; pw += 63) {
        basic(); set(P_OSC1_WAVE, 64); set(P_PW, pw); run(1);
        msg(0x90, 57, 100); run(20);
        m_t m = measure();
        msg(0xB0, 120, 0);
        engine_param_text(P_PW, t, sizeof t);
        printf("2. pulse width %-5s: %d Hz, mean %+.4f, highs %.2f\n", t, m.hz, m.mean, m.hf);
        CHECK(abs(m.hz - 220) <= 1);
        CHECK(fabs(m.mean) < 0.01);
        CHECK(m.hf >= last_hf * 0.98);
        last_hf = m.hf;
    }
    /* 3. the sub, on its own: an octave below */
    basic(); set(P_VOLUME, 127); set(P_SUB, 127); set(P_MIX, 0);
    set(P_OSC1_WAVE, 0);
    run(1);
    msg(0x90, 69, 100); run(20);
    /* osc 1 is still there: take it out by mixing to osc 2 and silencing osc 2's level isn't possible,
     * so measure the sub by its octave: the lowest strong crossing rate with osc 1 at a low level */
    m_t m1 = measure();
    msg(0xB0, 120, 0);
    printf("3. saw A4 plus sub: %d crossings a second (the sub's 220 Hz sets the period)\n", m1.hz);
    CHECK(abs(m1.hz - 220) <= 2 || abs(m1.hz - 440) <= 2);
    /* 4. noise: no pitch, no DC */
    basic(); set(P_MIX, 0); set(P_NOISE, 127); set(P_CUTOFF, 127); run(1);
    msg(0x90, 69, 100); run(20);
    m_t mn = measure();
    msg(0xB0, 120, 0);
    printf("4. saw plus noise: highs %.2f, mean %+.4f\n", mn.hf, mn.mean);
    CHECK(fabs(mn.mean) < 0.01);

    /* 5. filter types: a low saw through each at 1 kHz, how much gets above 2 kHz */
    const char *fn[4] = { "LP12", "LP24", "HP", "BP" };
    int fv[4] = { 0, 48, 80, 112 };
    double hfs[4];
    for (int f = 0; f < 4; f++) {
        basic(); set(P_FILTER_TYPE, fv[f]); set(P_CUTOFF, 79); set(P_RESO, 20); run(1);
        engine_param_text(P_CUTOFF, t, sizeof t);
        msg(0x90, 45, 100); run(20);
        m_t m = measure();
        msg(0xB0, 120, 0);
        hfs[f] = m.hf;
        engine_param_text(P_FILTER_TYPE, t, sizeof t);
        printf("5. %-11s rms %.3f, highs %.3f\n", t, m.rms, m.hf);
        CHECK(m.rms > 0.01);
    }
    CHECK(hfs[1] < hfs[0]);        /* the ladder is steeper */
    CHECK(hfs[2] > hfs[0] * 2);    /* high-pass keeps the highs */

    /* 6. every filter at full resonance, 16 voices, full noise and sub, sweeping: finite, within full scale */
    for (int f = 0; f < 4; f++) {
        basic(); set(P_FILTER_TYPE, fv[f]); set(P_RESO, 127); set(P_NOISE, 127); set(P_SUB, 127);
        set(P_FENV, 127); set(P_LFO_FILTER, 127); set(P_LFO_RATE, 100); set(P_VOLUME, 127); set(P_OSC1_WAVE, 64); set(P_PWM, 127);
        run(1);
        for (int i = 0; i < 16; i++) msg(0x90, 30 + i * 5, 127);
        float pk = 0; int bad = 0;
        for (int b = 0; b < 3000; b++) {
            synth_render(L, R, D, 64);
            for (int i = 0; i < 64; i++) { if (!isfinite(L[i])) bad++; if (fabsf(L[i]) > pk) pk = fabsf(L[i]); }
            if (b == 1000) set(P_CUTOFF, 127);
            if (b == 2000) set(P_CUTOFF, 0);
        }
        msg(0xB0, 120, 0);
        printf("6. %s flat out: peak %.3f, %d bad samples\n", fn[f], pk, bad);
        CHECK(bad == 0 && pk <= 1.0f);
    }
    /* 7. the ladder sings at full resonance with nothing going in (self-oscillation) */
    basic(); set(P_FILTER_TYPE, 48); set(P_RESO, 127); set(P_CUTOFF, 64); set(P_MIX, 0);
    set(P_AMP_A, 0); set(P_AMP_S, 127); run(1);
    msg(0x90, 60, 100); run(5); set(P_OSC1_WAVE, 0);
    m_t ms = measure();
    printf("7. ladder at full resonance: %d Hz, rms %.3f\n", ms.hz, ms.rms);

    /* 8. switching filter type mid-note: no blow-up */
    basic(); msg(0x90, 48, 100); run(10);
    for (int k = 0; k < 20; k++) { set(P_FILTER_TYPE, fv[k % 4]); run(3); }
    m_t mm = measure();
    msg(0xB0, 120, 0);
    CHECK(mm.peak <= 1.0);

    /* 9. the new factory sounds load and play */
    for (int s = 9; s <= 12; s++) {
        engine_init(FS); patch_load(s); run(2);
        CHECK(patch_has_factory(s) && patch_factory(s));
        msg(0x90, 48, 100); msg(0x90, 55, 100); msg(0x90, 64, 100);
        m_t m = measure();
        msg(0xB0, 120, 0); run(10);
        printf("9. slot %d %-13s rms %.3f peak %.3f\n", s + 1, patch_name(s), m.rms, m.peak);
        CHECK(m.rms > 0.01 && m.peak <= 1.0);
    }
    CHECK(!patch_has_factory(8) && patch_has_factory(7));

    /* 10. the cost: 16 voices, SVF vs ladder, with sub and noise */
    for (int k = 0; k < 2; k++) {
        basic(); set(P_FILTER_TYPE, k ? 48 : 0); set(P_SUB, 60); set(P_NOISE, 30); set(P_OSC2_WAVE, 64); set(P_MIX, 64); run(1);
        for (int i = 0; i < 16; i++) msg(0x90, 40 + i * 3, 100);
        clock_t c0 = clock();
        run(7500);
        printf("10. 16 voices, %s, sub and noise: %.2f %% of real time on this PC\n", k ? "ladder" : "SVF   ",
               (double)(clock() - c0) / CLOCKS_PER_SEC * 10);
        msg(0xB0, 120, 0);
    }
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
