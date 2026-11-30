/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Checks the patch backup file of step 11 on a PC.
 *   cc -O2 -I../main backup_test.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/patch.c -lm -o backup_test && ./backup_test */
#include "synth.h"
#include "patch.h"
#include <stdio.h>
#include <string.h>
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); fails++; } } while (0)
static float L[64], R[64];
static void run(int b) { while (b--) synth_render(L, R, NULL, 64); }
int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "backup_test.txt";
    char msg[96];
    synth_init(48000); patch_init(); run(2);
    /* a patch of our own in slot 9 */
    patch_load(0); run(2);
    synth_set_param(P_CUTOFF, 33); synth_set_param(P_ARP, 22); synth_set_param(P_UNISON, 64); run(2);
    patch_save(8, "My Sound"); run(2);
    int n = patch_export(path, msg, sizeof msg);
    printf("1. export: %d (%s)\n", n, msg);
    int used = 0; for (int i = 0; i < PATCH_SLOTS; i++) used += patch_used(i);
    CHECK(n == used && n > 20);
    /* spoil things, then restore */
    patch_factory_restore(8); patch_save(0, "Spoilt"); run(2);
    CHECK(!patch_used(8) && !strcmp(patch_name(0), "Spoilt"));
    n = patch_import(path, msg, sizeof msg);
    run(2);
    printf("2. import: %d (%s); slot 9 \"%s\", slot 1 \"%s\"\n", n, msg, patch_name(8), patch_name(0));
    CHECK(n == used && patch_used(8) && !strcmp(patch_name(8), "My Sound") && !strcmp(patch_name(0), "Warm Saw"));
    patch_load(8); run(2);
    CHECK(engine_param_value(P_CUTOFF) == 33 && engine_param_value(P_ARP) == 22 && engine_param_value(P_UNISON) == 64);
    /* a hand-made file: one slot, some settings missing, an unknown one, odd spacing, out of range */
    FILE *f = fopen(path, "w");
    fprintf(f, "# made by hand\n\n  [slot 30]  \nname =   Hand Made  \ncutoff=200\nresonance = 10\nfuture_thing = 5\nnonsense line\n");
    fclose(f);
    n = patch_import(path, msg, sizeof msg);
    printf("3. hand-made file: %d (%s); slot 30 \"%s\"; slot 9 still \"%s\"\n", n, msg, patch_name(29), patch_name(8));
    CHECK(n == 1 && !strcmp(patch_name(29), "Hand Made") && !strcmp(patch_name(8), "My Sound"));
    patch_load(29); run(2);
    printf("   cutoff %d (clamped), resonance %d, volume %d (default)\n", engine_param_value(P_CUTOFF), engine_param_value(P_RESO), engine_param_value(P_VOLUME));
    CHECK(engine_param_value(P_CUTOFF) == 127 && engine_param_value(P_RESO) == 10 && engine_param_value(P_VOLUME) == engine_param_initial(P_VOLUME));
    /* no file, an empty file: nothing changes */
    remove(path);
    CHECK(patch_import(path, msg, sizeof msg) < 0);
    printf("4. no file: %s\n", msg);
    f = fopen(path, "w"); fprintf(f, "# nothing\n"); fclose(f);
    CHECK(patch_import(path, msg, sizeof msg) < 0);
    printf("4. empty file: %s\n", msg);
    remove(path);
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
