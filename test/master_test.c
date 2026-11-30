/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Checks steps 13 and 37c on a PC: the volume fader is a master, kept when patches change; each patch has
 * its own level instead; older patches and backups keep their balance.
 *   cc -O2 -I../main master_test.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/patch.c -lm -o master_test && ./master_test */
#include "synth.h"
#include "patch.h"
void patch_test_saved_volume(uint8_t v);   /* (patch.c, PC only) */
#include <stdio.h>
#include <string.h>
#include <math.h>
static float L[64], R[64], D[64];
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); fails++; } } while (0)
static void msg(int s, int a, int b) { midi_msg_t m = { 0, (uint8_t)s, (uint8_t)a, (uint8_t)b }; synth_midi(&m); }
static void run(int b) { while (b--) synth_render(L, R, D, 64); }
static double level(int slot)
{
    patch_load(slot); run(2);
    msg(0x90, 60, 100); run(50);
    double a = 0;
    for (int b = 0; b < 200; b++) { synth_render(L, R, D, 64); for (int i = 0; i < 64; i++) a += D[i] * D[i]; }
    msg(0xB0, 120, 0); run(400);
    return 20 * log10(sqrt(a / (200 * 64.0)));
}
int main(int argc, char **argv)
{
    char t[32], m[96];
    synth_init(48000); patch_init(); patch_start(); run(2);
    /* 1. the fader at 60: changing patch keeps it */
    msg(0xB0, 85, 60); run(2);
    int slots[] = { 0, 19, 23, 15, 1 };
    for (int i = 0; i < 5; i++) {
        patch_load(slots[i]); run(2);
        engine_param_text(P_LEVEL, t, sizeof t);
        printf("1. %-13s master %d, patch level %s, edited %d\n", patch_name(slots[i]), engine_param_value(P_VOLUME), t, patch_edited());
        CHECK(engine_param_value(P_VOLUME) == 60 && !patch_edited());
    }
    /* 2. moving the fader doesn't mark the patch as changed */
    msg(0xB0, 85, 90); run(2);
    CHECK(engine_param_value(P_VOLUME) == 90 && !patch_edited());
    msg(0xB0, 7, 70); run(2);                                 /* CC 7 is the master too */
    CHECK(engine_param_value(P_VOLUME) == 70);
    /* 3. the master scales every patch alike (step 37: even dB steps, so 110 -> 55 is 55 x 0.571 = 31.4 dB down) */
    msg(0xB0, 85, 110); run(2);
    double a0 = level(0), a1 = level(19);
    msg(0xB0, 85, 55); run(2);
    double b0 = level(0), b1 = level(19);
    printf("3. master 110 -> 55: Warm Saw %.1f -> %.1f dB, Combo Organ %.1f -> %.1f dB\n", a0, b0, a1, b1);
    CHECK(fabs((a0 - b0) - (a1 - b1)) < 1.0 && fabs(a0 - b0 - 31.4) < 1.0);   /* (the soft clipper bends loud ones a little) */
    /* 4. an older backup (no patch_level): its volume becomes its level */
    const char *path = argc > 1 ? argv[1] : "master_test.txt";
    FILE *f = fopen(path, "w");
    fprintf(f, "[slot 30]\nname = Old Quiet\nvolume = 55\n[slot 31]\nname = New\npatch_level = 100\nvolume = 20\n");
    fclose(f);
    patch_import(path, m, sizeof m);
    remove(path);
    patch_load(29); run(2);
    int l30 = engine_param_value(P_LEVEL), v30 = engine_param_value(P_VOLUME);
    patch_load(30); run(2);
    int l31 = engine_param_value(P_LEVEL), v31 = engine_param_value(P_VOLUME);
    printf("4. old backup: level %d (from its volume 55); new backup: level %d; the master stays at the fader (55): %d, %d\n", l30, l31, v30, v31);
    CHECK(l30 == 55 && l31 == 100 && v30 == 55 && v31 == 55);
    /* 5. step 37c: the saved level survives start-up. The screen (and its 200 ms volume watch) starts about
     * 1.5 s before the sound; the watch used to take the engine's default for a new level, so the saved
     * one was lost. Here, a fresh start: 72 read from flash, the watch running first. */
    synth_init(48000); patch_init();
    patch_test_saved_volume(72);
    for (int i = 0; i < 8; i++) patch_volume_watch();       /* 1.6 s of the screen before the sound */
    patch_start(); run(2);
    for (int i = 0; i < 15; i++) { patch_volume_watch(); run(1); }   /* and 3 s after */
    printf("5. saved 72, the screen's watch running first: the master starts at %d\n", engine_param_value(P_VOLUME));
    CHECK(engine_param_value(P_VOLUME) == 72);

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
