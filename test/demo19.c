/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Writes STEP19_tones.wav (step 19): 31 Sync Lead (a riff, then the mod wheel sweeping the sync),
 * 32 Ring Bell (a short original tune), and 2 Fat Bass with the drive turned up, Warm then Hard.
 *   cc -O2 -I../main demo19.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/patch.c -lm -o demo19 && ./demo19 */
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
static void note(int n, int v, int on_ms, int gap_ms) { msg(0x90, n, v); run_ms(on_ms); msg(0x80, n, 0); run_ms(gap_ms); }
int main(void)
{
    f = fopen("STEP19_tones.wav", "wb"); fseek(f, 44, SEEK_SET);
    synth_init(48000); patch_init(); synth_set_master(110);
    /* Sync Lead: each note's filter envelope sweeps osc 2 */
    patch_load(30); run_ms(50);
    const int riff[8] = { 57, 60, 64, 67, 69, 67, 64, 60 };
    for (int r = 0; r < 2; r++) for (int i = 0; i < 8; i++) note(riff[i], 100, 230, 20);
    note(69, 110, 1200, 100);
    msg(0x90, 64, 100); run_ms(300);                       /* a held note, the wheel up and down */
    for (int w = 0; w <= 127; w += 3) { msg(0xB0, 1, w); run_ms(40); }
    for (int w = 127; w >= 0; w -= 3) { msg(0xB0, 1, w); run_ms(40); }
    msg(0x80, 64, 0); run_ms(1500);
    /* Ring Bell */
    patch_load(31); run_ms(50);
    const int tune[7] = { 72, 79, 76, 74, 72, 67, 72 }, len[7] = { 400, 400, 400, 400, 800, 400, 1600 };
    for (int i = 0; i < 7; i++) note(tune[i], 100, len[i], 0);
    run_ms(2500);
    /* Fat Bass, drive Warm 0 -> full, then Hard */
    patch_load(1); run_ms(50);
    const int bass[8] = { 33, 33, 45, 33, 36, 33, 43, 31 };
    for (int ty = 0; ty < 2; ty++) {
        synth_set_param(P_DRIVE_TYPE, ty ? 127 : 0);
        for (int r = 0; r < 4; r++) {
            synth_set_param(P_DRIVE, r * 42);
            for (int i = 0; i < 8; i++) note(bass[i], 110, 180, 70);
        }
    }
    synth_set_param(P_DRIVE, 0); run_ms(1500);
    hdr(); fclose(f);
    printf("STEP19_tones.wav: %.1f s\n", frames / 48000.0);
    return 0;
}
