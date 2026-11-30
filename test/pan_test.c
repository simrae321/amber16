/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Checks step 22 on a PC: panning the two parts.
 *   cc -O2 -I../main pan_test.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/patch.c -lm -o pan_test && ./pan_test */
#include "synth.h"
#include "patch.h"
#include "engine.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#define FS 48000
static float L[64], R[64], D[64];
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); fails++; } } while (0)
static void msg(int s, int a, int b) { midi_msg_t m = { 0, (uint8_t)s, (uint8_t)a, (uint8_t)b }; synth_midi(&m); }
static void run(int b) { while (b--) synth_render(L, R, D, 64); }
static double el, er; static float jump, lastl, lastr;
static void meter(int blocks)
{
    el = er = 0; jump = 0;
    for (int b = 0; b < blocks; b++) {
        synth_render(L, R, D, 64);
        for (int i = 0; i < 64; i++) {
            el += L[i] * L[i]; er += R[i] * R[i];
            float j = fabsf(L[i] - lastl); if (j > jump) jump = j;
            j = fabsf(R[i] - lastr); if (j > jump) jump = j;
            lastl = L[i]; lastr = R[i];
        }
    }
}
static double db(double x) { return 10 * log10(x > 1e-20 ? x : 1e-20); }
static void parts(int mode, int pa, int pb) { synth_parts_t p = { (uint8_t)mode, 60, { 0, 0 }, 0, { (int8_t)pa, (int8_t)pb } }; synth_set_parts(&p); run(2); }
static void dry(int part)
{
    synth_set_edit_part(part);
    synth_set_param(P_CHORUS, 0); synth_set_param(P_DLY_LEVEL, 0); synth_set_param(P_REV_LEVEL, 0);
    synth_set_param(P_AMP_A, 0); synth_set_param(P_AMP_S, 127); synth_set_param(P_AMP_R, 0);
    synth_set_param(P_FENV, 0); synth_set_param(P_LFO_FILTER, 0); synth_set_param(P_VIB_DEPTH, 0); synth_set_param(P_DETUNE, 0);
    synth_set_edit_part(0); run(2);
}
int main(void)
{
    synth_init(FS); patch_init();
    dry(0); dry(1);
    /* 1. centred: both sides the same, as before */
    parts(PARTS_SPLIT, 0, 0);
    msg(0x90, 72, 100); run(20); meter(300);
    double c_l = el, c_r = er;
    printf("1. centre: left %.1f dB, right %.1f dB\n", db(el), db(er));
    CHECK(fabs(db(el) - db(er)) < 0.01);
    /* 2. Part A hard right: nothing left, right +3 dB, the same power; moved without a click */
    parts(PARTS_SPLIT, 100, 0); meter(300);
    printf("2. A hard right: left %.0f dB, right %+.2f dB against the centre; total %+.2f dB; biggest step %.3f\n",
           db(el) - db(c_l), db(er) - db(c_r), db(el + er) - db(c_l + c_r), jump);
    CHECK(el < 1e-9 * c_l && fabs(db(er) - db(c_r) - 3.01) < 0.05 && fabs(db(el + er) - db(c_l + c_r)) < 0.05);
    /* 3. 30 % left: the same power, left louder */
    parts(PARTS_SPLIT, -30, 0); meter(300);
    printf("3. A at L 30: left %+.2f dB, right %+.2f dB; total %+.2f dB\n", db(el) - db(c_l), db(er) - db(c_r), db(el + er) - db(c_l + c_r));
    CHECK(el > er && fabs(db(el + er) - db(c_l + c_r)) < 0.05);
    msg(0x80, 72, 0); run(20);
    /* 4. two parts apart: B (left hand) left, A right */
    parts(PARTS_SPLIT, 60, -60);
    msg(0x90, 48, 100); run(20); meter(300);
    printf("4. B at L 60, its key: left %.1f dB above right\n", db(el) - db(er));
    CHECK(el > 5 * er);
    msg(0x80, 48, 0); run(20);
    msg(0x90, 72, 100); run(20); meter(300);
    printf("   A at R 60, its key: right %.1f dB above left\n", db(er) - db(el));
    CHECK(er > 5 * el);
    msg(0x80, 72, 0); run(20);
    /* 5. the reverb stays on both sides: A hard right, with reverb, the left still hears it */
    synth_set_param(P_REV_LEVEL, 127); run(2);
    parts(PARTS_SPLIT, 100, 0);
    msg(0x90, 72, 100); run(20); meter(300);
    printf("5. A hard right with reverb: left %.1f dB below right (the reverb)\n", db(er) - db(el));
    CHECK(el > 1e-4 * er && el < er);
    msg(0x80, 72, 0); run(200);
    /* 6. kept in a performance, and through a card backup */
    parts(PARTS_SPLIT, -40, 70);
    perf_save(5);
    parts(PARTS_SINGLE, 0, 0);
    char m[96];
    CHECK(patch_export("/tmp/pan_backup.txt", m, sizeof m) > 0);
    perf_clear(5);
    CHECK(patch_import("/tmp/pan_backup.txt", m, sizeof m) > 0);
    perf_recall(5); run(2);
    synth_parts_t g; synth_get_parts(&g);
    printf("6. performance 6 through a card backup: pans %d and %d\n", g.pan[0], g.pan[1]);
    CHECK(g.pan[0] == -40 && g.pan[1] == 70);
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
