/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Checks the voice modes of step 10 (poly / mono / legato, unison) on a PC.
 *   cc -O2 -I../main voice_test.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/patch.c -lm -o voice_test && ./voice_test */
#include "synth.h"
#include "patch.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#define FS 48000
static float L[64], R[64], D[64];
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); fails++; } } while (0)
static void msg(int s, int a, int b) { midi_msg_t m = { 0, (uint8_t)s, (uint8_t)a, (uint8_t)b }; synth_midi(&m); }
static void set(int p, int v) { synth_set_param(p, v); }
static void run(int b) { while (b--) synth_render(L, R, D, 64); }
static double rms(int blocks) { double a = 0; for (int b = 0; b < blocks; b++) { synth_render(L, R, D, 64); for (int i = 0; i < 64; i++) a += D[i] * D[i]; } return sqrt(a / (blocks * 64.0)); }
static int hz(void)                                         /* rising zero crossings in a second */
{
    int z = 0; float prev = 0;
    for (int b = 0; b < 750; b++) { synth_render(L, R, D, 64); for (int i = 0; i < 64; i++) { if (prev < 0 && D[i] >= 0) z++; prev = D[i]; } }
    return z;
}
static void plain(void)
{
    engine_init(FS); run(1);
    set(P_CUTOFF, 127); set(P_FENV, 0); set(P_MIX, 0); set(P_AMP_A, 0); set(P_AMP_S, 127); set(P_AMP_R, 0);
    set(P_VEL_AMP, 0); set(P_KEYTRACK, 0);
    run(2);
}
int main(void)
{
    synth_init(FS); patch_init();

    /* 1. poly unison 4: each note takes 4 voices; 4 notes fill all 16; a 5th takes the oldest 4 */
    plain(); set(P_UNISON, 64); run(2);
    msg(0x90, 60, 100); run(5);
    int v1 = synth_active_voices();
    msg(0x90, 64, 100); msg(0x90, 67, 100); msg(0x90, 72, 100); run(5);
    int v4 = synth_active_voices();
    msg(0x90, 76, 100); run(5);
    int v5 = synth_active_voices();
    printf("1. unison 4: one note %d voices, four notes %d, a fifth %d\n", v1, v4, v5);
    CHECK(v1 == 4 && v4 == 16 && v5 == 16);
    msg(0xB0, 120, 0); run(5);

    /* 2. unison is about as loud as one voice (1/sqrt(n)), and wider in pitch */
    plain(); msg(0x90, 57, 100); run(20);
    double r1 = rms(375);
    msg(0xB0, 120, 0); set(P_UNISON, 107); set(P_UNI_DETUNE, 127); run(5);
    msg(0x90, 57, 100); run(20);
    double r8 = rms(375);
    printf("2. one voice %.3f, 8-voice unison %.3f (%.1f dB)\n", r1, r8, 20 * log10(r8 / r1));
    CHECK(fabs(20 * log10(r8 / r1)) < 4.0);
    msg(0xB0, 120, 0); run(5);

    /* 3. mono: the last key wins; let it go and the held key comes back; let that go: silence */
    plain(); set(P_VOICE_MODE, 64); run(2);
    msg(0x90, 57, 100); run(20);                             /* A3 220 Hz */
    msg(0x90, 69, 100); run(20);                             /* A4 440 Hz */
    int f2 = hz(), nv = synth_active_voices();
    msg(0x80, 69, 0); run(20);
    int f1 = hz();
    msg(0x80, 57, 0); run(200);
    int left = synth_active_voices();
    printf("3. mono: second key %d Hz (%d voice), back to the first %d Hz, then %d voices\n", f2, nv, f1, left);
    CHECK(abs(f2 - 440) <= 2 && nv == 1 && abs(f1 - 220) <= 2 && left == 0);

    /* 4. mono restarts the envelope on a new key; legato doesn't (a pluck: no sustain) */
    for (int m = 0; m < 2; m++) {
        plain(); set(P_VOICE_MODE, m ? 127 : 64); set(P_AMP_S, 0); set(P_AMP_D, 20); run(2);
        msg(0x90, 57, 100); run(400);                         /* the pluck has died away */
        msg(0x90, 60, 100); run(2);
        double r = rms(40);
        printf("4. %s: second key while the first is held: level %.3f\n", m ? "legato" : "mono  ", r);
        CHECK(m ? r < 0.001 : r > 0.005);
        msg(0xB0, 123, 0); run(100);
    }
    /* 5. legato with glide: the pitch slides (one voice, so the pitch can be counted) */
    plain(); set(P_VOICE_MODE, 127); set(P_GLIDE, 100); run(2);
    msg(0x90, 57, 100); run(200);
    msg(0x90, 69, 100);
    int early = 0; { float prev = 0; for (int b = 0; b < 75; b++) { synth_render(L, R, D, 64); for (int i = 0; i < 64; i++) { if (prev < 0 && D[i] >= 0) early++; prev = D[i]; } } }
    run(400);
    int late = hz();
    printf("5. legato, glide: %d voice; first 0.1 s %d crossings (gliding up from 22), then %d Hz\n", synth_active_voices(), early, late);
    CHECK(synth_active_voices() == 1 && early > 22 && early < 40 && abs(late - 440) <= 2);
    /* 6. changing the mode with keys down leaves nothing stuck */
    set(P_VOICE_MODE, 0); run(400);
    msg(0x80, 57, 0); msg(0x80, 69, 0); run(200);
    printf("6. mode changed with keys held, then let go: %d voices\n", synth_active_voices());
    CHECK(synth_active_voices() == 0);
    /* 7. the arpeggiator through a legato unison stack */
    engine_init(FS); patch_load(24); run(2);                 /* Unison Lead */
    set(P_ARP, 22); run(2);
    msg(0x90, 60, 100); msg(0x90, 64, 100); run(200);
    int va = synth_active_voices();
    msg(0x80, 60, 0); msg(0x80, 64, 0); set(P_ARP, 0); run(300);
    printf("7. arp into Unison Lead: %d voices while it plays, %d after\n", va, synth_active_voices());
    CHECK(va == 4 && synth_active_voices() == 0);

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
