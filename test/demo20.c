/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Writes STEP20_chords.wav (step 20): chord memory on 35 Dub Chord. A minor 7 is learned, then
 * a one-finger line plays whole chords; the octave goes up one for the second half. Then 33 Fuzz
 * Bass and 34 Sync Growl, the two sounds there was no room for in step 19.
 *   cc -O2 -I../main demo20.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/patch.c -lm -o demo20 && ./demo20 */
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
    f = fopen("STEP20_chords.wav", "wb"); fseek(f, 44, SEEK_SET);
    synth_init(48000); patch_init(); synth_set_master(110);
    patch_load(34); run_ms(50);
    const int8_t m7[4] = { 0, 3, 7, 10 };
    synth_set_chord(m7, 4, true);
    /* an offbeat skank: 100 BPM eighths, chords on the "and" */
    const int roots[8] = { 57, 57, 55, 55, 53, 53, 52, 52 };
    for (int half = 0; half < 2; half++) {
        synth_set_octave(half);
        for (int bar = 0; bar < 8; bar++)
            for (int beat = 0; beat < 4; beat++) { run_ms(300); note(roots[bar], 70 + 40 * (beat == 1 || beat == 3), 120, 180); }
    }
    synth_set_octave(0); synth_set_chord(NULL, 0, false);
    run_ms(2500);
    patch_load(32); run_ms(50);
    const int bass[8] = { 33, 33, 45, 33, 36, 38, 40, 31 };
    for (int r = 0; r < 2; r++) for (int i = 0; i < 8; i++) note(bass[i], r ? 127 : 70, 200, 60);
    run_ms(800);
    patch_load(33); run_ms(50);
    msg(0x90, 40, 110); run_ms(1500);
    for (int w = 0; w <= 127; w += 4) { msg(0xB0, 1, w); run_ms(60); }
    msg(0xB0, 1, 0); msg(0x80, 40, 0); run_ms(1500);
    hdr(); fclose(f);
    printf("STEP20_chords.wav: %.1f s\n", frames / 48000.0);
    return 0;
}
