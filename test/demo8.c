/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Renders STEP08_arp.wav: 14 Arp Pluck through a few chords, then the other modes and settings.
 *   cc -O2 -I../main demo8.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/patch.c -lm -o demo8 && ./demo8 */
#include "synth.h"
#include "patch.h"
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <math.h>
#define FS 48000
#define MAXS (FS * 40)
static int16_t out[MAXS * 2];
static long pos;
static float L[64], R[64];
static void msg(int s, int a, int b) { midi_msg_t m = { 0, (uint8_t)s, (uint8_t)a, (uint8_t)b }; synth_midi(&m); }
static void play(double s) { long end = pos + (long)(s * FS); while (pos + 64 <= end && pos + 64 <= MAXS) { synth_render(L, R, NULL, 64); for (int i = 0; i < 64; i++) { out[2 * (pos + i)] = (int16_t)(L[i] * 32767); out[2 * (pos + i) + 1] = (int16_t)(R[i] * 32767); } pos += 64; } }
static void chord(const int *n, int k, double s) { for (int i = 0; i < k; i++) msg(0x90, n[i], 100); play(s); for (int i = 0; i < k; i++) msg(0x80, n[i], 0); }
int main(void)
{
    synth_init(FS); patch_init();
    patch_load(13); play(0.05);
    int c1[] = { 57, 60, 64 }, c2[] = { 53, 57, 60 }, c3[] = { 55, 59, 62 }, c4[] = { 52, 55, 59 };
    printf("Arp Pluck, up 2 octaves, at %.1f s\n", (double)pos / FS);
    chord(c1, 3, 2.0); chord(c2, 3, 2.0); chord(c3, 3, 2.0); chord(c4, 3, 2.0);
    play(0.6);
    printf("up & down at %.1f s\n", (double)pos / FS);
    synth_set_param(P_ARP, 64); chord(c1, 3, 3.0); play(0.4);
    printf("random, 1/16 triplets, 3 octaves at %.1f s\n", (double)pos / FS);
    synth_set_param(P_ARP, 86); synth_set_param(P_ARP_DIV, 86); synth_set_param(P_ARP_OCT, 64); chord(c2, 3, 3.0); play(0.4);
    printf("Warm Saw, as played, 1/8 at 100 BPM, long notes at %.1f s\n", (double)pos / FS);
    patch_load(0); play(0.02);
    synth_set_param(P_ARP, 107); synth_set_param(P_ARP_TEMPO, 38); synth_set_param(P_ARP_DIV, 22); synth_set_param(P_ARP_GATE, 120);
    int c5[] = { 60, 67, 64, 72 }; chord(c5, 4, 5.0); play(1.5);
    FILE *f = fopen("STEP08_arp.wav", "wb"); long n = pos; uint32_t data = n * 4, riff = 36 + data, fl = 16, sr = FS, br = FS * 4; uint16_t pcm = 1, ch = 2, ba = 4, bps = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fl, 4, 1, f); fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f); fwrite(&br, 4, 1, f); fwrite(&ba, 2, 1, f); fwrite(&bps, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f); fwrite(out, 4, n, f); fclose(f);
    int pk = 0; for (long i = 0; i < n * 2; i++) { int a = abs(out[i]); if (a > pk) pk = a; }
    printf("%.1f s, peak %.1f dBFS\n", (double)n / FS, 20 * log10(pk / 32767.0));
    return 0;
}
