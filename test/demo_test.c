/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Checks the demo player of step 12 on a PC: plays every built-in piece through the synth (and
 * writes STEP12_demos.wav, the first 25 s of each), and reads a MIDI file.
 *   cc -O2 -I../main demo_test.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/smf.c ../main/demos.c ../main/patch.c -lm -o demo_test && ./demo_test test.mid */
#include "synth.h"
#include "patch.h"
#include "seq.h"
#include "smf.h"
#include "demos.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#define FS 48000
static float L[64], R[64];
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); fails++; } } while (0)
static int16_t *wav; static long wpos, wmax = (long)FS * 200;
static void out(void) { for (int i = 0; i < 64 && wpos < wmax; i++, wpos++) { wav[2 * wpos] = (int16_t)(L[i] * 32767); wav[2 * wpos + 1] = (int16_t)(R[i] * 32767); } }

int main(int argc, char **argv)
{
    wav = malloc(sizeof(int16_t) * 2 * wmax);
    synth_init(FS); patch_init();
    for (int d = 0; d < g_demo_count; d++) {
        const demo_t *x = &g_demos[d];
        engine_init(FS);
        patch_load(x->slot);
        for (const demo_set_t *s = x->sets; s->param >= 0; s++) synth_set_param(s->param, s->value);
        seq_play(x->ev, x->n);
        double acc = 0; float pk = 0; long n = 0, blocks = 0;
        int bad = 0;
        while (seq_playing() && blocks < 750L * 300) {
            synth_render(L, R, NULL, 64);
            for (int i = 0; i < 64; i++) { if (!isfinite(L[i])) bad++; acc += L[i] * L[i]; if (fabsf(L[i]) > pk) pk = fabsf(L[i]); }
            n += 64;
            if (blocks < 750L * 25) out();
            blocks++;
        }
        for (int b = 0; b < 750 * 4; b++) { synth_render(L, R, NULL, 64); if (b < 750 * 2) out(); }   /* the tail */
        int left = synth_active_voices();
        printf("%-27s %5.1f s (expected %5.1f)  rms %5.1f dB  peak %.2f  voices after %d\n", x->title, n / (double)FS,
               x->ev[x->n - 1].ms / 1000.0, 20 * log10(sqrt(acc / n)), pk, left);
        CHECK(!bad && fabs(n / (double)FS - x->ev[x->n - 1].ms / 1000.0) < 0.05 && left == 0 && pk <= 1.0f);
    }
    FILE *f = fopen("STEP12_demos.wav", "wb"); uint32_t data = wpos * 4, riff = 36 + data, fl = 16, sr = FS, br = FS * 4; uint16_t pcm = 1, ch = 2, ba = 4, bps = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fl, 4, 1, f); fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f); fwrite(&br, 4, 1, f); fwrite(&ba, 2, 1, f); fwrite(&bps, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f); fwrite(wav, 4, wpos, f); fclose(f);
    printf("STEP12_demos.wav: %.1f s\n", wpos / (double)FS);

    /* stopping part-way leaves nothing sounding */
    engine_init(FS); patch_load(g_demos[0].slot);
    seq_play(g_demos[0].ev, g_demos[0].n);
    for (int b = 0; b < 750 * 3; b++) synth_render(L, R, NULL, 64);
    seq_stop();
    for (int b = 0; b < 750 * 4; b++) synth_render(L, R, NULL, 64);
    printf("stopped after 3 s: playing %d, voices %d\n", seq_playing(), synth_active_voices());
    CHECK(!seq_playing() && synth_active_voices() == 0);

    /* a MIDI file (made by tools/make_test_mid.py) */
    if (argc > 1) {
        FILE *m = fopen(argv[1], "rb");
        if (!m) { printf("no %s\n", argv[1]); return 1; }
        static uint8_t buf[65536]; size_t len = fread(buf, 1, sizeof buf, m); fclose(m);
        seq_event_t *ev; char msg[64];
        int n = smf_parse(buf, len, &ev, msg, sizeof msg);
        printf("MIDI file: %d events (%s)\n", n, msg);
        for (int i = 0; i < n; i++) printf("   %5u ms  %02X %3d %3d\n", ev[i].ms, ev[i].status, ev[i].d1, ev[i].d2);
        /* expected: see make_test_mid.py */
        CHECK(n == 8);
        CHECK(ev[0].ms == 0 && ev[0].status == 0x90 && ev[0].d1 == 60);
        CHECK(ev[1].ms == 500 && (ev[1].status & 0xF0) == 0x80);           /* 1 beat at 120 */
        CHECK(ev[2].ms == 500 && ev[2].status == 0x91 && ev[2].d1 == 64);  /* second track, same moment, off before on */
        CHECK(ev[3].ms == 750 && ev[3].d1 == 64);                          /* half a beat later: still 120 */
        CHECK(ev[4].ms == 1000 && ev[4].d1 == 67 && ev[4].d2 == 100);      /* the tempo halves at 1 s */
        CHECK(ev[5].ms == 2000 && ev[5].d1 == 67 && ev[5].d2 == 0);         /* note-on with velocity 0 = off, running status */
        CHECK(ev[6].ms == 2000 && ev[6].status == 0xB0 && ev[6].d1 == 64);
        CHECK(ev[7].ms == 3000);
        free(ev);
        CHECK(smf_parse((const uint8_t *)"hello there!!!", 14, &ev, msg, sizeof msg) < 0);
        printf("not a MIDI file: %s\n", msg);
    }
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
