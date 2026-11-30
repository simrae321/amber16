/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Renders STEP16_seq.wav: the sequencer's pattern 1 on 17 Acid Bass (set to Legato, so slides glide),
 * twisting the cutoff; then pattern 2 on 10 Ladder Bass. Also checks a card backup keeps the patterns.
 *   cc -O2 -I../main demo16.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/patch.c -lm -o demo16 && ./demo16 */
#include "synth.h"
#include "patch.h"
#include "steps.h"
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#define FS 48000
#define MAXS (FS * 40)
static int16_t out[MAXS * 2];
static long pos;
static float L[64], R[64];
static void play(double s) { long end = pos + (long)(s * FS); while (pos + 64 <= end && pos + 64 <= MAXS) { synth_render(L, R, NULL, 64); for (int i = 0; i < 64; i++) { out[2 * (pos + i)] = (int16_t)(L[i] * 32767); out[2 * (pos + i) + 1] = (int16_t)(R[i] * 32767); } pos += 64; } }
int main(void)
{
    synth_init(FS); patch_init();
    patch_load(16); synth_set_param(P_VOICE_MODE, 127); synth_set_param(P_GLIDE, 30); play(0.05);
    steps_select(0); steps_play(true);
    for (int b = 0; b < 8; b++) { synth_set_param(P_CUTOFF, 25 + b * 9); synth_set_param(P_RESO, 80 + b * 4); play(16 * 60.0 / 124 / 4); }
    steps_play(false); play(0.6);
    printf("after pattern 1: %d voices\n", synth_active_voices());
    patch_load(9); play(0.05);
    steps_select(1); steps_play(true); play(8 * 60.0 / 100); steps_play(false); play(1.2);
    printf("after pattern 2: %d voices\n", synth_active_voices());
    FILE *f = fopen("STEP16_seq.wav", "wb"); long n = pos; uint32_t data = n * 4, riff = 36 + data, fl = 16, sr = FS, br = FS * 4; uint16_t pcm = 1, ch = 2, ba = 4, bps = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fl, 4, 1, f); fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f); fwrite(&br, 4, 1, f); fwrite(&ba, 2, 1, f); fwrite(&bps, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f); fwrite(out, 4, n, f); fclose(f);
    int pk = 0; for (long i = 0; i < n * 2; i++) { int a = abs(out[i]); if (a > pk) pk = a; }
    printf("STEP16_seq.wav: %.1f s, peak %.1f dBFS\n", (double)n / FS, 20 * log10(pk / 32767.0));
    /* backup: the patterns go out and come back */
    char msg[96];
    pattern_t keep = *steps_pattern(0);
    patch_export("demo16_backup.txt", msg, sizeof msg);
    printf("%s\n", msg);
    memset(steps_pattern(0), 0, sizeof(pattern_t));
    patch_import("demo16_backup.txt", msg, sizeof msg);
    const pattern_t *b = steps_pattern(0);
    int same = keep.len == b->len && keep.bpm == b->bpm && keep.gate == b->gate && keep.swing == b->swing;
    for (int i = 0; i < STEPS_MAX; i++)                       /* every step: on or a rest, and the notes played */
        if (keep.s[i].flags != b->s[i].flags || ((keep.s[i].flags & ST_ON) && keep.s[i].note != b->s[i].note)) same = 0;
    printf("%s; pattern 1 the same again: %s\n", msg, same ? "yes" : "NO");
    remove("demo16_backup.txt");
    return !same || synth_active_voices() != 0;
}
