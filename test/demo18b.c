/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Writes STEP18b_demos.wav: the four built-in demo pieces added in step 18b (Two Hands, Gymnopedie No. 1,
 * Gatekeeper, Sample and Hold), set up as the Demos button does: both parts, their patches and settings.
 *   cc -O2 -I../main demo18b.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/patch.c ../main/demos.c -lm -o demo18b && ./demo18b */
#include "synth.h"
#include "patch.h"
#include "demos.h"
#include "seq.h"
#include <stdio.h>
#include <stdint.h>
#include <math.h>
static FILE *f; static long frames;
static double acc[2]; static float pk;
static void blocks(int nb) { float L[64], R[64];
    for (int b = 0; b < nb; b++) { synth_render(L, R, NULL, 64);
        for (int i = 0; i < 64; i++) { int16_t s[2] = { (int16_t)lrintf(L[i] * 30000), (int16_t)lrintf(R[i] * 30000) }; fwrite(s, 2, 2, f);
            if (fabsf(L[i]) > pk) pk = fabsf(L[i]); }
        frames += 64; } }
static void hdr(void) { uint32_t d = frames * 4, r = 48000, br = r * 4, x; uint16_t ch = 2, bits = 16, al = 4, fmt = 1; fseek(f, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, f); x = 36 + d; fwrite(&x, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); x = 16; fwrite(&x, 4, 1, f);
    fwrite(&fmt, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&r, 4, 1, f); fwrite(&br, 4, 1, f); fwrite(&al, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&d, 4, 1, f); }
int main(void)
{
    f = fopen("STEP18b_demos.wav", "wb"); fseek(f, 44, SEEK_SET);
    synth_init(48000); patch_init(); synth_set_master(110);
    for (int i = 6; i < g_demo_count; i++) {
        const demo_t *d = &g_demos[i];
        synth_parts_t sp = { (uint8_t)d->mode, (uint8_t)d->split, { (int8_t)d->oct_a, (int8_t)d->oct_b }, (int8_t)d->balance };
        synth_set_parts(&sp);
        if (d->slot_b >= 0) {
            patch_load_part(1, d->slot_b);
            synth_set_edit_part(1);
            for (const demo_set_t *x = d->sets_b; x->param >= 0; x++) synth_set_param(x->param, x->value);
            synth_set_edit_part(0);
        }
        patch_load_part(0, d->slot);
        for (const demo_set_t *x = d->sets; x->param >= 0; x++) synth_set_param(x->param, x->value);
        blocks(10);
        seq_play(d->ev, d->n);
        int maxa = 0, maxb = 0; pk = 0;
        long start = frames;
        while (seq_playing()) { blocks(1); if (engine_part_voices(0) > maxa) maxa = engine_part_voices(0); if (engine_part_voices(1) > maxb) maxb = engine_part_voices(1); }
        blocks(750 * 3);                                 /* the tails */
        printf("%-18s %5.1f s  peak %.2f  voices A %d B %d\n", d->title, (frames - start) / 48000.0, pk, maxa, maxb);
    }
    hdr(); fclose(f);
    printf("STEP18b_demos.wav: %.1f s\n", frames / 48000.0);
    return 0;
}
