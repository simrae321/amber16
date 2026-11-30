/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Renders STEP08b_patches.wav: the ten new factory sounds, slots 15-24.
 *   cc -O2 -I../main demo8b.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/patch.c -lm -o demo8b && ./demo8b */
#include "synth.h"
#include "patch.h"
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <math.h>
#define FS 48000
#define MAXS (FS * 90)
static int16_t out[MAXS * 2];
static long pos;
static float L[64], R[64];
static void msg(int s, int a, int b) { midi_msg_t m = { 0, (uint8_t)s, (uint8_t)a, (uint8_t)b }; synth_midi(&m); }
static void play(double s) { long end = pos + (long)(s * FS); while (pos + 64 <= end && pos + 64 <= MAXS) { synth_render(L, R, NULL, 64); for (int i = 0; i < 64; i++) { out[2 * (pos + i)] = (int16_t)(L[i] * 32767); out[2 * (pos + i) + 1] = (int16_t)(R[i] * 32767); } pos += 64; } }
static void chord(const int *n, int k, int v, double s, double gap) { for (int i = 0; i < k; i++) msg(0x90, n[i], v); play(s); for (int i = 0; i < k; i++) msg(0x80, n[i], 0); play(gap); }
static void line(const int *n, int k, double len, double gap, int legato) {
    for (int i = 0; i < k; i++) {
        msg(0x90, n[i], i % 2 ? 90 : 120);
        if (legato && i) msg(0x80, n[i - 1], 0);
        play(len);
        if (!legato) { msg(0x80, n[i], 0); play(gap); }
    }
    if (legato) msg(0x80, n[k - 1], 0);
}
int main(void)
{
    synth_init(FS); patch_init();
    int am[] = { 57, 60, 64, 69 }, f[] = { 53, 57, 60, 65 }, c[] = { 48, 55, 60, 64 }, g[] = { 55, 59, 62, 67 };
    for (int p = 14; p <= 23; p++) {
        patch_load(p); play(0.02);
        printf("%d %s at %.1f s\n", p + 1, patch_name(p), (double)pos / FS);
        switch (p) {
        case 15: { int n[] = { 69, 72, 74, 76, 74, 72, 69, 67, 69 }; line(n, 9, 0.3, 0, 1); play(1.0); break; }
        case 16: { int n[] = { 33, 33, 45, 33, 36, 48, 33, 43, 33, 33, 45, 46, 33, 36, 31, 33 };
                   for (int i = 0; i < 16; i++) { if (i == 8) msg(0xB0, 1, 90); msg(0x90, n[i], i % 4 == 0 ? 127 : 80); play(0.12); msg(0x80, n[i], 0); play(0.025); }
                   msg(0xB0, 1, 0); play(0.8); break; }
        case 17: chord(c, 4, 120, 0.15, 0.35); chord(c, 4, 120, 0.15, 0.2); chord(g, 4, 120, 0.15, 0.35); chord(f, 4, 120, 0.15, 1.2); break;
        case 18: { int n[] = { 76, 79, 84, 83, 79, 76 }; line(n, 6, 0.35, 0.05, 0); play(2.5); break; }
        case 19: chord(c, 4, 100, 1.2, 0.05); chord(f, 4, 100, 1.2, 0.05); chord(g, 4, 100, 1.5, 0.5); break;
        case 20: chord(am, 4, 90, 6.0, 2.0); break;
        case 21: chord(am, 3, 90, 3.0, 0); chord(f, 3, 90, 3.0, 1.2); break;
        case 22: { int n[] = { 60, 63, 65, 67, 70, 67, 65, 63 }; msg(0xB0, 1, 0);
                   for (int r = 0; r < 2; r++) { if (r) msg(0xB0, 1, 110); for (int i = 0; i < 8; i++) { msg(0x90, n[i], i % 2 ? 80 : 120); play(0.13); msg(0x80, n[i], 0); play(0.05); } }
                   msg(0xB0, 1, 0); play(0.6); break; }
        case 23: { int n[] = { 36, 36, 43, 41, 36, 34, 36 }; line(n, 7, 0.35, 0.05, 0); play(0.8); break; }
        default: chord(am, 4, 95, 2.5, 0.2); chord(f, 4, 85, 2.5, 2.0); break;
        }
        msg(0xB0, 120, 0); play(0.4);
    }
    FILE *fo = fopen("STEP08b_patches.wav", "wb"); long n = pos; uint32_t data = n * 4, riff = 36 + data, fl = 16, sr = FS, br = FS * 4; uint16_t pcm = 1, ch = 2, ba = 4, bps = 16;
    fwrite("RIFF", 1, 4, fo); fwrite(&riff, 4, 1, fo); fwrite("WAVEfmt ", 1, 8, fo); fwrite(&fl, 4, 1, fo); fwrite(&pcm, 2, 1, fo); fwrite(&ch, 2, 1, fo); fwrite(&sr, 4, 1, fo); fwrite(&br, 4, 1, fo); fwrite(&ba, 2, 1, fo); fwrite(&bps, 2, 1, fo);
    fwrite("data", 1, 4, fo); fwrite(&data, 4, 1, fo); fwrite(out, 4, n, fo); fclose(fo);
    int pk = 0; for (long i = 0; i < n * 2; i++) { int a = abs(out[i]); if (a > pk) pk = a; }
    printf("%.1f s, peak %.1f dBFS\n", (double)n / FS, 20 * log10(pk / 32767.0));
    return 0;
}
