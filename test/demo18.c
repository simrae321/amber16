/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Writes STEP18_mod.wav (step 18): the four new sounds that use LFO 2 and the matrix:
 * 27 S&H Bleeps (with the mod wheel speeding it up), 28 Trance Gate, 29 Drift Pad, 30 Singing Lead.
 *   cc -O2 -I../main demo18.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/patch.c -lm -o demo18 && ./demo18 */
#include "synth.h"
#include "patch.h"
#include <stdio.h>
#include <stdint.h>
#include <math.h>
static FILE *f; static long frames;
static void msg(int s, int a, int b) { midi_msg_t m = { 0, (uint8_t)s, (uint8_t)a, (uint8_t)b }; synth_midi(&m); }
static void run_ms(int ms) { float L[64], R[64]; int blocks = ms * 48 / 64;
    for (int b = 0; b < blocks; b++) { synth_render(L, R, NULL, 64);
        for (int i = 0; i < 64; i++) { int16_t s[2] = { (int16_t)lrintf(L[i] * 30000), (int16_t)lrintf(R[i] * 30000) }; fwrite(s, 2, 2, f); }
        frames += 64; } }
static void hdr(void) { uint32_t d = frames * 4, r = 48000, br = r * 4, x; uint16_t ch = 2, bits = 16, al = 4, fmt = 1; fseek(f, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, f); x = 36 + d; fwrite(&x, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); x = 16; fwrite(&x, 4, 1, f);
    fwrite(&fmt, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&r, 4, 1, f); fwrite(&br, 4, 1, f); fwrite(&al, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&d, 4, 1, f); }
static void chord(const int *n, int k, int vel, int ms) { for (int i = 0; i < k; i++) msg(0x90, n[i], vel); run_ms(ms); for (int i = 0; i < k; i++) msg(0x80, n[i], 0); }
int main(void)
{
    f = fopen("STEP18_mod.wav", "wb"); fseek(f, 44, SEEK_SET);
    synth_init(48000); patch_init(); synth_set_master(110);
    /* S&H Bleeps: a held note, the wheel brought up and down */
    patch_load(26); run_ms(50);
    msg(0x90, 57, 100); run_ms(2000);
    for (int w = 0; w <= 127; w += 4) { msg(0xB0, 1, w); run_ms(60); }
    run_ms(800);
    for (int w = 127; w >= 0; w -= 4) { msg(0xB0, 1, w); run_ms(40); }
    msg(0x80, 57, 0); run_ms(1500);
    /* Trance Gate: four chords */
    patch_load(27); run_ms(50);
    const int c1[3] = { 57, 60, 64 }, c2[3] = { 53, 57, 60 }, c3[3] = { 55, 59, 62 }, c4[3] = { 52, 55, 59 };
    chord(c1, 3, 100, 2000); chord(c2, 3, 100, 2000); chord(c3, 3, 100, 2000); chord(c4, 3, 100, 2000);
    run_ms(1200);
    /* Drift Pad: slow chords */
    patch_load(28); run_ms(50);
    const int d1[4] = { 48, 55, 62, 64 }, d2[4] = { 45, 52, 59, 60 };
    chord(d1, 4, 90, 4500); run_ms(300); chord(d2, 4, 90, 4500);
    run_ms(2500);
    /* Singing Lead: a short original tune, long notes to let the vibrato grow; soft and hard notes */
    patch_load(29); run_ms(50);
    const int tune[8] = { 69, 72, 76, 74, 72, 71, 72, 69 }, len[8] = { 400, 400, 1600, 400, 400, 400, 400, 2400 };
    const int vel[8] = { 70, 80, 120, 70, 80, 70, 90, 110 };
    for (int i = 0; i < 8; i++) { msg(0x90, tune[i], vel[i]); run_ms(len[i]); msg(0x80, tune[i], 0); }
    run_ms(2500);
    hdr(); fclose(f);
    printf("STEP18_mod.wav: %.1f s\n", frames / 48000.0);
    return 0;
}
