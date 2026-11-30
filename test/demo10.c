/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Renders STEP10_unison.wav: 25 Unison Lead (legato, 4-voice unison) and 26 Super Saw (3-voice unison pads).
 *   cc -O2 -I../main demo10.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/patch.c -lm -o demo10 && ./demo10 */
#include "synth.h"
#include "patch.h"
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <math.h>
#define FS 48000
#define MAXS (FS * 30)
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
    patch_load(24); play(0.02);
    printf("25 Unison Lead at %.1f s\n", (double)pos / FS);
    { int n[] = { 69, 72, 74, 76, 79, 76, 74, 72, 74, 69 }; line(n, 10, 0.32, 0, 1); play(1.2); }
    msg(0xB0, 120, 0); play(0.3);
    patch_load(25); play(0.02);
    printf("26 Super Saw at %.1f s\n", (double)pos / FS);
    chord(am, 4, 95, 2.4, 0.1); chord(f, 4, 90, 2.4, 0.1); chord(c, 4, 95, 2.4, 0.1); chord(g, 4, 95, 2.8, 2.5);
    FILE *fo = fopen("STEP10_unison.wav", "wb"); long n = pos; uint32_t data = n * 4, riff = 36 + data, fl = 16, sr = FS, br = FS * 4; uint16_t pcm = 1, ch = 2, ba = 4, bps = 16;
    fwrite("RIFF", 1, 4, fo); fwrite(&riff, 4, 1, fo); fwrite("WAVEfmt ", 1, 8, fo); fwrite(&fl, 4, 1, fo); fwrite(&pcm, 2, 1, fo); fwrite(&ch, 2, 1, fo); fwrite(&sr, 4, 1, fo); fwrite(&br, 4, 1, fo); fwrite(&ba, 2, 1, fo); fwrite(&bps, 2, 1, fo);
    fwrite("data", 1, 4, fo); fwrite(&data, 4, 1, fo); fwrite(out, 4, n, fo); fclose(fo);
    int pk = 0; for (long i = 0; i < n * 2; i++) { int a = abs(out[i]); if (a > pk) pk = a; }
    printf("%.1f s, peak %.1f dBFS\n", (double)n / FS, 20 * log10(pk / 32767.0));
    return 0;
}
