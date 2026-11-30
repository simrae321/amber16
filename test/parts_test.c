/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Checks the two parts of step 17 (Split, Layer, the arpeggiator on Part B) on a PC.
 *   cc -O2 -I../main parts_test.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/patch.c -lm -o parts_test && ./parts_test */
#include "synth.h"
#include "patch.h"
#include "engine.h"
#include "steps.h"
#include "arp.h"
#include <stdio.h>
#include <math.h>
#include <string.h>
#define FS 48000
static float L[64], R[64], D[64];
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); fails++; } } while (0)
static void msg(int s, int a, int b) { midi_msg_t m = { 0, (uint8_t)s, (uint8_t)a, (uint8_t)b }; synth_midi(&m); }
static void run(int b) { while (b--) synth_render(L, R, D, 64); }
static double rms(int blocks) { double a = 0; for (int b = 0; b < blocks; b++) { synth_render(L, R, D, 64); for (int i = 0; i < 64; i++) a += D[i] * D[i]; } return sqrt(a / (blocks * 64.0)); }
static double db(double x) { return 20 * log10(x > 1e-12 ? x : 1e-12); }
static int A(void) { return engine_part_voices(0); }
static int B(void) { return engine_part_voices(1); }
static void parts(int mode, int split, int oa, int ob, int bal)
{
    synth_parts_t p = { (uint8_t)mode, (uint8_t)split, { (int8_t)oa, (int8_t)ob }, (int8_t)bal };
    synth_set_parts(&p);
    run(2);
}
static void edit(int part, int p, int v) { synth_set_edit_part(part); synth_set_param(p, v); run(1); }
static void plain(int part)          /* a held tone, no effects */
{
    edit(part, P_AMP_A, 0); edit(part, P_AMP_S, 127); edit(part, P_AMP_R, 0); edit(part, P_UNISON, 0);
    edit(part, P_CHORUS, 0); edit(part, P_DLY_LEVEL, 0); edit(part, P_REV_LEVEL, 0); edit(part, P_ARP, 0);
    edit(part, P_VOICE_MODE, 0);
}
static int hz(void)                  /* rising zero crossings in a second */
{
    int z = 0; float prev = 0;
    for (int b = 0; b < 750; b++) { synth_render(L, R, D, 64); for (int i = 0; i < 64; i++) { if (prev < 0 && D[i] >= 0) z++; prev = D[i]; } }
    return z;
}

int main(void)
{
    synth_init(FS); patch_init();
    plain(0); plain(1);
    synth_set_edit_part(0);

    /* 1. single: everything to A */
    parts(PARTS_SINGLE, 60, 0, 0, 0);
    msg(0x90, 40, 100); msg(0x90, 70, 100); run(4);
    printf("1. single: A %d voices, B %d\n", A(), B());
    CHECK(A() == 2 && B() == 0);
    msg(0x80, 40, 0); msg(0x80, 70, 0); run(20);

    /* 2. split at C4: below to B, above to A */
    parts(PARTS_SPLIT, 60, 0, 0, 0);
    msg(0x90, 40, 100); msg(0x90, 45, 100); msg(0x90, 70, 100); run(4);
    printf("2. split: A %d, B %d\n", A(), B());
    CHECK(A() == 1 && B() == 2);
    /* the split point moved while keys are down: their note-offs still go where they went */
    parts(PARTS_SPLIT, 30, 0, 0, 0);
    msg(0x80, 40, 0); msg(0x80, 45, 0); msg(0x80, 70, 0); run(20);
    printf("   split moved with keys down, then released: A %d, B %d\n", A(), B());
    CHECK(A() == 0 && B() == 0);
    parts(PARTS_SPLIT, 60, 0, 0, 0);

    /* 3. layer: every key twice */
    parts(PARTS_LAYER, 60, 0, 0, 0);
    msg(0x90, 64, 100); run(4);
    printf("3. layer: A %d, B %d\n", A(), B());
    CHECK(A() == 1 && B() == 1);
    msg(0x80, 64, 0); run(20);
    CHECK(A() == 0 && B() == 0);

    /* 4. each part its own sound: B's cutoff turned right down, A's untouched */
    parts(PARTS_SPLIT, 60, 0, 0, 0);
    edit(1, P_LEVEL, 0);                            /* B silent */
    msg(0x90, 48, 100); run(20); double b_off = rms(100); msg(0x80, 48, 0);
    msg(0x90, 72, 100); run(20); double a_on = rms(100); msg(0x80, 72, 0); run(20);
    printf("4. B's level at 0: B's key %.1f dB, A's key %.1f dB\n", db(b_off), db(a_on));
    CHECK(db(b_off) < -90 && db(a_on) > -40);
    CHECK(engine_param_value_part(0, P_LEVEL) != 0);
    edit(1, P_LEVEL, engine_param_initial(P_LEVEL));

    /* 5. octaves: B down one */
    parts(PARTS_SPLIT, 60, 0, -1, 0);
    edit(0, P_MIX, 0); edit(1, P_MIX, 0);
    edit(0, P_CUTOFF, 127); edit(1, P_CUTOFF, 127);
    msg(0x90, 57, 100); run(4); int h = hz(); msg(0x80, 57, 0); run(20);   /* A3 on B, an octave down: 110 Hz */
    printf("5. A3 on Part B, an octave down: %d Hz\n", h);
    CHECK(h >= 108 && h <= 112);
    parts(PARTS_SPLIT, 60, 0, 0, 0);

    /* 6. balance: +6 dB turns A down 6 */
    msg(0x90, 72, 100); run(20); double a0 = rms(200);
    parts(PARTS_SPLIT, 60, 0, 0, 6); run(10); double a6 = rms(200);
    msg(0x80, 72, 0); run(20);
    printf("6. balance +6: A %.1f dB lower\n", db(a0) - db(a6));
    CHECK(fabs(db(a0) - db(a6) - 6.0) < 0.3);
    parts(PARTS_SPLIT, 60, 0, 0, 0);

    /* 7. the arpeggiator on B, A played over it */
    edit(1, P_ARP, 22);                            /* up */
    edit(1, P_ARP_TEMPO, 64);
    msg(0x90, 40, 100); msg(0x90, 44, 100); msg(0x90, 47, 100);
    int changes = 0, maxb = 0, prevb = -1, a_seen = 0;
    msg(0x90, 76, 100);
    for (int b = 0; b < 1500; b++) {
        run(1);
        if (B() != prevb) changes++;
        prevb = B();
        if (B() > maxb) maxb = B();
        if (A() == 1) a_seen++;
    }
    printf("7. arp on B: B's voices changed %d times (most at once %d); A held its note %d of 1500 blocks\n", changes, maxb, a_seen);
    CHECK(changes > 6 && maxb <= 2 && a_seen == 1500);
    CHECK(engine_param_value_part(0, P_ARP) == 0);  /* A's arp setting untouched */
    msg(0x80, 76, 0); msg(0x80, 40, 0); msg(0x80, 44, 0); msg(0x80, 47, 0); run(200);
    printf("   released: A %d, B %d\n", A(), B());
    CHECK(A() == 0 && B() == 0);

    /* 8. the pedal: B's arp holds the chord, A sustains */
    msg(0xB0, 64, 127);
    msg(0x90, 40, 100); msg(0x90, 72, 100); run(4);
    msg(0x80, 40, 0); msg(0x80, 72, 0); run(200);
    int a8 = A(); int arp_going = arp_length();
    msg(0xB0, 64, 0); run(200);
    printf("8. pedal down, keys up: A %d, arp pattern %d; pedal up: A %d, B %d\n", a8, arp_going, A(), B());
    CHECK(a8 == 1 && arp_going == 1 && A() == 0 && B() == 0);

    /* 9. changing mode with notes held: everything stops cleanly, nothing stuck */
    msg(0x90, 40, 100); msg(0x90, 72, 100); run(50);
    parts(PARTS_SINGLE, 60, 0, 0, 0);
    msg(0x80, 40, 0); msg(0x80, 72, 0); run(200);
    printf("9. back to Single with keys down: A %d, B %d\n", A(), B());
    CHECK(A() == 0 && B() == 0);
    /* in Single, the arp follows A's settings (off): a held key just sounds */
    msg(0x90, 40, 100); run(100);
    CHECK(A() == 1 && B() == 0);
    msg(0x80, 40, 0); run(20);

    /* 10. the step sequencer plays B in Split */
    parts(PARTS_SPLIT, 60, 0, 0, 0);
    edit(1, P_ARP, 0);
    steps_select(0); steps_play(true);
    int sb = 0, sa = 0;
    for (int b = 0; b < 1500; b++) { run(1); if (B()) sb++; if (A()) sa++; }
    steps_play(false); run(50);
    printf("10. step sequencer in Split: B sounding %d blocks, A %d\n", sb, sa);
    CHECK(sb > 300 && sa == 0);

    /* 11. knobs (CC) go to the part being edited */
    synth_set_edit_part(1);
    int cc = engine_param_cc(P_CUTOFF);
    int a_before = engine_param_value_part(0, P_CUTOFF);
    msg(0xB0, cc, 10); run(2);
    printf("11. cutoff knob while editing B: B %d, A %d (was %d)\n", engine_param_value_part(1, P_CUTOFF), engine_param_value_part(0, P_CUTOFF), a_before);
    CHECK(engine_param_value_part(1, P_CUTOFF) == 10 && engine_param_value_part(0, P_CUTOFF) == a_before);
    synth_set_edit_part(0);

    /* 12. all 16 voices shared: A can take what B isn't using */
    parts(PARTS_SPLIT, 60, 0, 0, 0);
    for (int i = 0; i < 16; i++) msg(0x90, 60 + i, 100);
    run(4);
    printf("12. 16 keys on A: A %d\n", A());
    CHECK(A() == 16);
    msg(0xB0, 123, 0); run(200);
    CHECK(A() == 0 && B() == 0);

    /* 13. performances: save, change everything, recall; then through a card backup */
    synth_set_edit_part(1); patch_load(16); run(2);           /* B: Acid Bass */
    synth_set_edit_part(0); patch_load(5); run(2);            /* A: Lead */
    parts(PARTS_SPLIT, 55, 1, -1, 3);
    perf_save(2);
    printf("13. performance 3 saved as \"%s\"\n", perf_name(2));
    CHECK(!strcmp(perf_name(2), "Acid Bass / Lead"));
    parts(PARTS_SINGLE, 60, 0, 0, 0);
    patch_load(0); synth_set_edit_part(1); patch_load(2); synth_set_edit_part(0); run(2);
    perf_recall(2); run(4);
    synth_parts_t got; synth_get_parts(&got);
    printf("    recalled: mode %d split %d oct %d/%d balance %d, A on %d, B on %d\n", got.mode, got.split, got.oct[0], got.oct[1], got.balance,
           patch_current_part(0) + 1, patch_current_part(1) + 1);
    CHECK(got.mode == PARTS_SPLIT && got.split == 55 && got.oct[0] == 1 && got.oct[1] == -1 && got.balance == 3);
    CHECK(patch_current_part(0) == 5 && patch_current_part(1) == 16);
    CHECK(engine_param_value_part(1, P_RESO) == 105 && !patch_edited_part(0) && !patch_edited_part(1));
    char m[96];
    CHECK(patch_export("/tmp/parts_backup.txt", m, sizeof m) > 0);
    printf("    %s\n", m);
    perf_clear(2);
    CHECK(!perf_used(2));
    CHECK(patch_import("/tmp/parts_backup.txt", m, sizeof m) > 0);
    printf("    %s: performance 3 \"%s\", patches %d and %d\n", m, perf_name(2), perf_slot(2, 0) + 1, perf_slot(2, 1) + 1);
    CHECK(perf_used(2) && perf_slot(2, 0) == 5 && perf_slot(2, 1) == 16 && perf_parts(2)->split == 55 && perf_parts(2)->balance == 3);

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
