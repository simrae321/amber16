/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Checks steps 32 to 35 and 38 on a PC: the pads play the drums, the keys still play the synth, and the two mix.
 * Writes STEP33_kit.wav: a two-bar beat on the pads with a bass line on the keys.
 *   cc -O2 -I../main drum_test.c ../main/drums.c ../main/synth.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/patch.c -lm -o drum_test && ./drum_test */
#include "synth.h"
#include "patch.h"
#include "engine.h"
#include "drums.h"
#include "steps.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <stdlib.h>
#define FS 48000
#define BLK 64
static float L[BLK], R[BLK], D[BLK];
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); fails++; } } while (0)
static void msg_c(int cable, int s, int a, int b) { midi_msg_t m = { (uint8_t)cable, (uint8_t)s, (uint8_t)a, (uint8_t)b }; synth_midi(&m); }
static void msg(int s, int a, int b) { msg_c(0, s, a, b); }
static void set(int p, int v) { synth_set_param(p, v); }

/* step 34: the sequencer's drum hits, counted, then played as usual */
static int s_seq_hits[DRUM_COUNT];
static void count_hit(int d, uint8_t v) { if (d >= 0 && d < DRUM_COUNT) s_seq_hits[d]++; drum_hit(d, v); }

/* step 35: the metronome's clicks, counted, then played as usual */
static int s_clicks, s_bar_clicks;
static void count_click(bool bar) { s_clicks++; s_bar_clicks += bar; drum_click(bar); }

/* the loudest sample over b blocks */
static float peak(int b)
{
    float pk = 0;
    while (b--) { synth_render(L, R, D, BLK); for (int i = 0; i < BLK; i++) pk = fmaxf(pk, fmaxf(fabsf(L[i]), fabsf(R[i]))); }
    return pk;
}
/* how long until the drums fall silent, in ms (up to 2 s) */
static int ring_ms(void)
{
    int b = 0;
    while (drum_active() && b < 1500) { synth_render(L, R, D, BLK); b++; }
    return b * BLK * 1000 / FS;
}

int main(void)
{
    synth_init(FS);
    patch_init();
    set(P_AMP_A, 0); set(P_AMP_S, 127); set(P_AMP_R, 0); set(P_CHORUS, 0); set(P_DLY_LEVEL, 0); set(P_REV_LEVEL, 0);
    peak(4);

    /* 1. a pad (channel 10, note 36) plays the kick, not a synth note */
    msg(0x99, 36, 120);
    float pk = peak(10);
    printf("1. pad 36: drums %s, synth voices %d, peak %.2f\n", drum_active() ? "on" : "off", engine_active_voices(), pk);
    CHECK(drum_active() && engine_active_voices() == 0 && pk > 0.1f);
    msg(0x89, 36, 0);
    msg(0xA9, 36, 90);                              /* its pressure goes nowhere */
    peak(2);
    CHECK(engine_active_voices() == 0);
    ring_ms();

    /* 2. a key (channel 1) still plays the synth, not the drums */
    msg(0x90, 48, 100);
    peak(4);
    printf("2. key 48 on channel 1: synth voices %d, drums %s\n", engine_active_voices(), drum_active() ? "on" : "off");
    CHECK(engine_active_voices() >= 1 && !drum_active());
    msg(0x80, 48, 0);
    peak(40);

    /* 3. channel 10 on another port (the DAW port, cable 1) is left to the synth */
    msg_c(1, 0x99, 36, 100);
    peak(4);
    printf("3. note 36 on cable 1: drums %s\n", drum_active() ? "on" : "off");
    CHECK(!drum_active());
    msg_c(1, 0x89, 36, 0);
    msg(0xB0, 123, 0);
    peak(40);

    /* 4. every pad's sound (step 33: all 16), and how long it rings */
    const struct { int note; const char *name; } pads[] = {
        { 40, "A1 open hat" }, { 41, "A2 low tom" }, { 42, "A3 closed hat" }, { 43, "A4 mid tom" },
        { 36, "A5 kick" }, { 37, "A6 rimshot" }, { 38, "A7 snare" }, { 39, "A8 clap" },
        { 48, "B1 claves" }, { 49, "B2 cymbal" }, { 50, "B3 maracas" }, { 51, "B4 cowbell" },
        { 44, "B5 closed hat" }, { 45, "B6 high tom" }, { 46, "B7 open hat" }, { 47, "B8 conga" } };
    for (int i = 0; i < 16; i++) {
        msg(0x99, pads[i].note, 127);
        peak(1);
        int ms = ring_ms() + BLK * 1000 / FS;
        printf("4. %-13s (note %d) rings %d ms\n", pads[i].name, pads[i].note, ms);
        CHECK(ms > 15 && ms < 2000);
    }

    /* 5. a closed hat cuts a ringing open one off */
    msg(0x99, 40, 127); peak(5);
    msg(0x99, 42, 127); peak(1);
    int cut = ring_ms();
    printf("5. open hat, then closed after 7 ms: silent %d ms later\n", cut);
    CHECK(cut < 100);

    /* 6. "all sound off" stops them */
    msg(0x99, 36, 127); peak(2);
    msg(0xB0, 120, 0); peak(1);
    printf("6. all sound off: drums %s\n", drum_active() ? "on" : "off");
    CHECK(!drum_active());

    /* 7. a beat with a bass line, to listen to, checked for NaNs and clipping; and the cost */
    patch_init();
    set(P_CHORUS, 0); set(P_DLY_LEVEL, 0); set(P_REV_LEVEL, 0);
    peak(4);
    const int step = FS * 60 / 112 / 4 / BLK;       /* a 16th note at 112 bpm, in blocks */
    const uint8_t kick[16] = {120,0,0,0, 0,0,0,90, 120,0,0,0, 0,0,100,0};
    const uint8_t snr[16]  = {0,0,0,0, 115,0,0,0, 0,0,0,0, 115,0,0,40};
    const uint8_t clp[16]  = {0,0,0,0, 0,0,0,0, 0,0,0,0, 100,0,0,0};
    const uint8_t hc[16]   = {90,0,60,0, 90,0,60,0, 90,0,60,0, 90,0,0,0};
    const uint8_t ho[16]   = {0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,80,0};
    const int bass[16]     = {36,0,0,36, 0,0,39,0, 36,0,0,36, 0,41,0,43};
    /* step 33: bar 1 adds cowbell and rimshot, bar 2 ends with a tom fill and a cymbal on the next 1 */
    const uint8_t bell[16] = {0,0,90,0, 0,0,90,0, 0,0,90,0, 0,0,90,0};
    const uint8_t rimz[16] = {0,0,0,80, 0,0,0,0, 0,80,0,0, 0,0,0,0};
    const uint8_t toms[16] = {0,0,0,0, 0,0,0,0, 0,0,0,0, 45,45,43,41};
    static short pcm[FS * 6 * 2];
    int frames = 0, nan = 0, clip = 0, last_bass = -1;
    double t_drums = 0;
    for (int s = 0; s < 32 + 8; s++) {
        int k = s % 16;
        if (s < 32) {
            if (kick[k]) msg(0x99, 36, kick[k]);
            if (snr[k]) msg(0x99, 38, snr[k]);
            if (clp[k]) msg(0x99, 39, clp[k]);
            if (hc[k]) msg(0x99, 42, hc[k]);
            if (ho[k]) msg(0x99, 40, ho[k]);
            if (s < 16 && bell[k]) msg(0x99, 51, bell[k]);
            if (s < 16 && rimz[k]) msg(0x99, 37, rimz[k]);
            if (s >= 16 && toms[k]) msg(0x99, toms[k], 110);
            if (bass[k]) { if (last_bass >= 0) msg(0x80, last_bass, 0); msg(0x90, bass[k], 100); last_bass = bass[k]; }
        } else if (last_bass >= 0) { msg(0x80, last_bass, 0); last_bass = -1; msg(0x99, 36, 120); msg(0x99, 49, 110); }
        for (int b = 0; b < step && frames + BLK <= FS * 6; b++) {
            synth_render(L, R, D, BLK);
            for (int i = 0; i < BLK; i++, frames++) {
                if (isnan(L[i]) || isnan(R[i])) nan++;
                if (fabsf(L[i]) >= 0.999f || fabsf(R[i]) >= 0.999f) clip++;
                pcm[2 * frames] = (short)lrintf(fmaxf(-1, fminf(1, L[i])) * 32000);
                pcm[2 * frames + 1] = (short)lrintf(fmaxf(-1, fminf(1, R[i])) * 32000);
            }
        }
    }
    /* the drums' own cost: all five ringing at once, the worst case */
    float zl[BLK], zr[BLK];
    clock_t c0 = clock();
    for (int r = 0; r < 2000; r++) {
        if (r % 200 == 0) for (int d = 0; d < DRUM_COUNT; d++) drum_hit(d == DRUM_HAT_CLOSED ? DRUM_HAT_OPEN : d, 127);   /* all 14 */
        memset(zl, 0, sizeof zl); memset(zr, 0, sizeof zr);
        drum_render_add(zl, zr, BLK);
    }
    t_drums = (double)(clock() - c0) / CLOCKS_PER_SEC / 2000;
    printf("7. beat + bass: %d frames, NaNs %d, clipped %d; drums cost %.1f%% of a block on this PC\n",
           frames, nan, clip, 100.0 * t_drums / ((double)BLK / FS));
    CHECK(nan == 0 && clip == 0);

    /* 8. step 32b: fader 9 (the master volume) sets the drums' level too (step 37: in even dB steps) */
    float lv[2]; const int mv[2] = { 110, 55 };
    for (int i = 0; i < 2; i++) {
        synth_set_master(mv[i]); peak(2);
        msg(0x99, 36, 100); lv[i] = peak(10); ring_ms();
    }
    synth_set_master(0); peak(2); msg(0x99, 36, 127); float silent = peak(10); ring_ms();
    synth_set_master(110); peak(2);
    printf("8. kick at master 110, 55, 0: peak %.2f, %.2f, %.3f\n", lv[0], lv[1], silent);
    CHECK(lv[0] > 0.1f && lv[1] > lv[0] * 0.02f && lv[1] < lv[0] * 0.04f && silent < 0.001f);   /* step 37: 31.4 dB */

    /* 9. step 34: the step sequencer plays a pattern's drum part (claves: short, so each hit is seen) */
    pattern_t *q = steps_pattern(5);
    memset(q, 0, sizeof(*q));
    q->len = 16; q->bpm = 120; q->gate = 50; q->swing = 50;
    for (int i = 0; i < 16; i += 4) q->drums[i] = 1u << DRUM_CLAVES;
    q->drum_acc[0] = 1u << DRUM_CLAVES;                     /* the first accented */
    steps_select(5); steps_play(true);
    int onsets = 0, n_blk = 2 * 16 * FS / 8 / BLK - 30;     /* two bars of 16ths at 120 bpm (less a little: */
                                                             /*   the third bar's first hit is due just at the end) */
    bool was = false; float pk_acc = 0, pk_plain = 0; int blk_in_bar = 16 * FS / 8 / BLK;
    for (int b = 0; b < n_blk; b++) {
        synth_render(L, R, D, BLK);
        bool on = drum_active();
        if (on && !was) { onsets++; if (getenv("DBG")) printf("   onset at block %d\n", b); }
        was = on;
        float pk2 = 0; for (int i = 0; i < BLK; i++) pk2 = fmaxf(pk2, fabsf(L[i]));
        int at = b % blk_in_bar;
        if (at < blk_in_bar / 8) pk_acc = fmaxf(pk_acc, pk2);
        else if (at >= blk_in_bar / 4 && at < blk_in_bar * 3 / 8) pk_plain = fmaxf(pk_plain, pk2);
    }
    steps_play(false); peak(20);
    printf("9. sequencer: %d claves hits in two bars (8 written); accented %.2f, plain %.2f\n", onsets, pk_acc, pk_plain);
    CHECK(onsets == 8 && pk_acc > pk_plain * 1.1f);

    /* 10. recording from the pads while it plays: into the nearest step, heard once */
    memset(q->drums, 0, sizeof(q->drums)); memset(q->drum_acc, 0, sizeof(q->drum_acc));
    steps_edited(5);
    steps_play(true); synth_render(L, R, D, BLK);           /* playing first, then Rec: no count-in (step 38) */
    steps_record(true);
    int step_blk = FS / 8 / BLK;                             /* a 16th at 120 bpm, in blocks (~11.7) */
    for (int b = 1; b < 2 * step_blk + step_blk / 4; b++) synth_render(L, R, D, BLK);   /* a quarter into step 3 */
    msg(0x99, 75, 120);                                      /* GM claves: a hard hit, early in step 3 */
    for (int b = 0; b < 4 * step_blk + step_blk * 3 / 4; b++) synth_render(L, R, D, BLK);   /* 3/4 into step 7 */
    msg(0x99, 42, 70);                                       /* closed hat, late in step 7: goes to step 8 */
    steps_set_drum_out(count_hit);                           /* count what the sequencer plays */
    memset(s_seq_hits, 0, sizeof(s_seq_hits));
    for (int b = 0; b < 3 * step_blk; b++) synth_render(L, R, D, BLK);
    int hat_onsets = s_seq_hits[DRUM_HAT_CLOSED];
    steps_set_drum_out(drum_hit);
    steps_play(false); steps_record(false); peak(20);
    printf("10. live: claves in step %s (accented %s), hat in step %s; the sequencer played it %d more time(s) as step 8 passed\n",
           q->drums[2] & (1u << DRUM_CLAVES) ? "3" : "?", q->drum_acc[2] & (1u << DRUM_CLAVES) ? "yes" : "no",
           q->drums[7] & (1u << DRUM_HAT_CLOSED) ? "8" : "?", hat_onsets);
    CHECK((q->drums[2] & (1u << DRUM_CLAVES)) && (q->drum_acc[2] & (1u << DRUM_CLAVES)));
    CHECK((q->drums[7] & (1u << DRUM_HAT_CLOSED)) && !(q->drum_acc[7] & (1u << DRUM_HAT_CLOSED)) && hat_onsets == 0);

    /* 11. recording while stopped: into the cursor's step, which stays put */
    steps_set_cursor(10); steps_record(true);
    msg(0x99, 36, 100); msg(0x99, 38, 100); peak(2);
    steps_record(false);
    printf("11. stopped: kick and snare both in step 11: %s; cursor still at %d\n",
           (q->drums[10] & 3) == 3 ? "yes" : "no", steps_cursor() + 1);
    CHECK((q->drums[10] & 3) == 3 && steps_cursor() == 10);
    ring_ms();

    /* 12. Rec off: pads play but write nothing */
    uint16_t before = q->drums[0];
    steps_play(true); peak(3); msg(0x99, 49, 100); peak(3); steps_play(false); peak(20);
    CHECK(q->drums[0] == before && !(q->drums[1] & (1u << DRUM_CYMBAL)));
    printf("12. Rec off: nothing written\n");

    /* 13. the backup file keeps the drum parts */
    char m2[96];
    q->drums[15] |= 1u << DRUM_COWBELL; q->drum_acc[15] |= 1u << DRUM_COWBELL;
    pattern_t keep = *q;
    int ex = patch_export("drum_backup.txt", m2, sizeof m2);
    memset(q->drums, 0, sizeof(q->drums)); memset(q->drum_acc, 0, sizeof(q->drum_acc));
    int im = patch_import("drum_backup.txt", m2, sizeof m2);
    bool same = !memcmp(q->drums, keep.drums, sizeof(keep.drums)) && !memcmp(q->drum_acc, keep.drum_acc, sizeof(keep.drum_acc));
    printf("13. backup and restore: %s\n", same ? "drum parts the same" : "DIFFERENT");
    CHECK(ex > 0 && im > 0 && same);
    remove("drum_backup.txt");

    /* 14. the starting patterns have drums */
    steps_defaults();
    int hits = 0; for (int i = 0; i < 16; i++) hits += __builtin_popcount(steps_pattern(0)->drums[i]) + __builtin_popcount(steps_pattern(1)->drums[i]);
    printf("14. starting patterns 1 and 2: %d drum hits\n", hits);
    CHECK(hits > 20);

    /* 15. starting pattern 1 on Acid Bass, four bars, to listen to (STEP34_seq.wav) */
    for (int i = 0; i < PATCH_SLOTS; i++) if (!strcmp(patch_name(i), "Acid Bass")) { patch_load(i); break; }
    synth_set_param(P_VOICE_MODE, 127);                      /* legato, so the slides glide */
    peak(4);
    steps_select(0); steps_play(true);
    {
        const int nf = 4 * 16 * (FS * 60 / 124 / 4);         /* four bars at 124 bpm */
        static short sq[FS * 9 * 2];
        int fr = 0, bad = 0;
        while (fr + BLK <= nf) {
            synth_render(L, R, D, BLK);
            for (int i = 0; i < BLK; i++, fr++) {
                if (isnan(L[i]) || fabsf(L[i]) >= 0.999f) bad++;
                sq[2 * fr] = (short)lrintf(L[i] * 32000); sq[2 * fr + 1] = (short)lrintf(R[i] * 32000);
            }
        }
        steps_play(false); peak(40);
        FILE *w = fopen("STEP34_seq.wav", "wb");
        unsigned h2[11] = { 0x46464952, 36 + fr * 4, 0x45564157, 0x20746d66, 16, 0x00020001, FS, FS * 4, 0x00100004, 0x61746164, fr * 4 };
        fwrite(h2, 4, 11, w); fwrite(sq, 4, fr, w); fclose(w);
        printf("15. pattern 1 with its drums, 4 bars: %d frames, %d bad samples\n", fr, bad);
        CHECK(bad == 0);
    }

    /* 16. step 35: the metronome: a click each beat, a higher one on the bar; none when off; not in the synth's output */
    {
        pattern_t *mq = steps_pattern(6);
        memset(mq, 0, sizeof(*mq));
        mq->len = 16; mq->bpm = 120; mq->gate = 50; mq->swing = 60;          /* swing: beats still on time */
        steps_set_click_out(count_click);
        msg(0xB0, 120, 0); peak(800);                                      /* let the last test's reverb die away */
        s_clicks = s_bar_clicks = 0;
        steps_metronome(true); steps_select(6); steps_play(true);
        float out_pk = 0, clk_pk = 0, clk[BLK];
        for (int b = 0; b < 2 * 16 * FS / 8 / BLK - 30; b++) {              /* two bars */
            synth_render(L, R, D, BLK);
            synth_click_render(clk, BLK);
            for (int i = 0; i < BLK; i++) { out_pk = fmaxf(out_pk, fabsf(L[i])); clk_pk = fmaxf(clk_pk, fabsf(clk[i])); }
        }
        steps_play(false); peak(10);
        int on_clicks = s_clicks, on_bars = s_bar_clicks;
        s_clicks = 0; steps_metronome(false); steps_play(true); peak(400); steps_play(false); peak(10);
        printf("16. metronome: %d clicks in two bars (%d on the bar), click peak %.2f, synth output %.3f; off: %d clicks\n",
               on_clicks, on_bars, clk_pk, out_pk, s_clicks);
        CHECK(on_clicks == 8 && on_bars == 2 && clk_pk > 0.05f && clk_pk < 0.5f && out_pk < 0.001f && s_clicks == 0);
        steps_set_click_out(drum_click);
    }

    /* 17. step 38: a one-bar count-in when recording. Tick off: the count-in clicks anyway. */
    {
        steps_metronome(false);
        pattern_t *cq = steps_pattern(7);
        memset(cq, 0, sizeof(*cq));
        cq->len = 16; cq->bpm = 120; cq->gate = 50; cq->swing = 50;
        cq->drums[0] = 1u << DRUM_CLAVES;                    /* so the pattern's start can be seen */
        steps_set_click_out(count_click);
        steps_set_drum_out(count_hit);
        memset(s_seq_hits, 0, sizeof(s_seq_hits));
        s_clicks = s_bar_clicks = 0;
        steps_select(7); steps_record(true); steps_play(true);
        const int step_blk = FS / 8 / BLK;                   /* a 16th at 120 bpm, ~11.7 blocks */
        int beats_seen = 0, last_beat = 0, first_hit_blk = -1;
        bool early_ok = true;
        for (int b = 0; b < 30 * step_blk; b++) {
            if (b == 6 * step_blk) msg(0x90, 60, 100);       /* a key on beat 2: sounds, not recorded */
            if (b == 6 * step_blk + 2) msg(0x80, 60, 0);
            if (b == 15 * step_blk + step_blk * 3 / 4) { msg(0x99, 38, 120); msg(0x90, 64, 100); }   /* just before the 1 */
            if (b == 15 * step_blk + step_blk * 3 / 4 + 2) msg(0x80, 64, 0);
            synth_render(L, R, D, BLK);
            int ci = steps_count_in();
            if (ci && ci != last_beat) { beats_seen++; last_beat = ci; }
            if (ci && steps_pos() >= 0) early_ok = false;   /* the pattern mustn't start while counting */
            if (first_hit_blk < 0 && s_seq_hits[DRUM_CLAVES]) first_hit_blk = b;
        }
        steps_play(false); steps_record(false); peak(20);
        int bar_ms = (int)((long)first_hit_blk * BLK * 1000 / FS);
        printf("17. count-in: %d clicks (%d high), beats shown %d, pattern started after %d ms (a bar is 2000)%s\n",
               s_clicks, s_bar_clicks, beats_seen, bar_ms, early_ok ? "" : ", STARTED EARLY");
        CHECK(s_clicks == 4 + 0 && s_bar_clicks == 1 && beats_seen == 4 && early_ok && bar_ms >= 1990 && bar_ms <= 2020);
        printf("    the key on beat 2 recorded: %s; the snare and key just before the 1 in step 1: %s, %s; snare heard twice: %s\n",
               (cq->s[0].flags & ST_ON) && cq->s[0].note == 60 ? "YES" : "no",
               cq->drums[0] & (1u << DRUM_SNARE) ? "yes" : "no",
               (cq->s[0].flags & ST_ON) && cq->s[0].note == 64 ? "yes" : "no",
               s_seq_hits[DRUM_SNARE] ? "YES" : "no");
        CHECK((cq->drums[0] & (1u << DRUM_SNARE)) && (cq->drum_acc[0] & (1u << DRUM_SNARE)) && cq->s[0].note == 64 &&
              (cq->s[0].flags & ST_ON) && s_seq_hits[DRUM_SNARE] == 0);
        int other = 0; for (int i = 1; i < 16; i++) other += (cq->s[i].flags & ST_ON) != 0;
        CHECK(other == 0);
        /* without Rec: no count-in, the pattern starts at once */
        memset(s_seq_hits, 0, sizeof(s_seq_hits)); s_clicks = 0;
        steps_play(true);
        for (int b = 0; b < 3; b++) synth_render(L, R, D, BLK);
        printf("    without Rec: counting in %d, the pattern's first step at once %s, clicks %d\n", steps_count_in(),
               s_seq_hits[DRUM_CLAVES] ? "yes" : "no", s_clicks);
        CHECK(steps_count_in() == 0 && s_seq_hits[DRUM_CLAVES] == 1 && s_clicks == 0);
        steps_play(false); peak(20);
        /* Stop during the count-in: nothing left counting */
        steps_record(true); steps_play(true); for (int b = 0; b < 2 * step_blk; b++) synth_render(L, R, D, BLK);
        steps_play(false); synth_render(L, R, D, BLK);
        CHECK(steps_count_in() == 0);
        steps_record(false);
        steps_set_click_out(drum_click);
        steps_set_drum_out(drum_hit);
    }

    FILE *f = fopen("STEP33_kit.wav", "wb");
    unsigned hdr[11] = { 0x46464952, 36 + frames * 4, 0x45564157, 0x20746d66, 16, 0x00020001, FS, FS * 4, 0x00100004, 0x61746164, frames * 4 };
    fwrite(hdr, 4, 11, f); fwrite(pcm, 4, frames, f); fclose(f);

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
