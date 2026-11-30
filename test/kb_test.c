/* SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 * Checks step 20 on a PC: the octave buttons, chord memory and 64 patch slots.
 *   cc -O2 -I../main kb_test.c ../main/synth.c ../main/drums.c ../main/engine.c ../main/fx.c ../main/arp.c ../main/seq.c ../main/steps.c ../main/patch.c -lm -o kb_test && ./kb_test */
#include "synth.h"
#include "patch.h"
#include "engine.h"
#include "seq.h"
#include "arp.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#define FS 48000
static float L[64], R[64], D[64];
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); fails++; } } while (0)
static void msg(int s, int a, int b) { midi_msg_t m = { 0, (uint8_t)s, (uint8_t)a, (uint8_t)b }; synth_midi(&m); }
static void run(int b) { while (b--) synth_render(L, R, D, 64); }
static void set(int p, int v) { synth_set_param(p, v); }
static int hz(void)
{
    int z = 0; float prev = 0;
    for (int b = 0; b < 750; b++) { synth_render(L, R, D, 64); for (int i = 0; i < 64; i++) { if (prev < 0 && D[i] >= 0) z++; prev = D[i]; } }
    return z;
}
static int voices(void) { return engine_active_voices(); }

int main(void)
{
    synth_init(FS);
    patch_init();
    set(P_AMP_A, 0); set(P_AMP_S, 127); set(P_AMP_R, 0); set(P_MIX, 0); set(P_CUTOFF, 127); set(P_OSC1_WAVE, 127);
    set(P_CHORUS, 0); set(P_DLY_LEVEL, 0); set(P_REV_LEVEL, 0); set(P_VIB_DEPTH, 0); set(P_DETUNE, 0);
    run(2);

    /* 1. octave buttons: A3 played sounds at 220, then 440 (+1), 110 (-1) */
    int h[3]; const int o[3] = { 0, 1, -1 };
    for (int i = 0; i < 3; i++) { synth_set_octave(o[i]); run(1); msg(0x90, 57, 100); run(4); h[i] = hz(); msg(0x80, 57, 0); run(10); }
    printf("1. octave 0, +1, -1: A3 sounds at %d, %d, %d Hz\n", h[0], h[1], h[2]);
    CHECK(h[0] >= 218 && h[0] <= 222 && h[1] >= 437 && h[1] <= 443 && h[2] >= 108 && h[2] <= 112);
    /* changed while a key is held: its note still ends */
    synth_set_octave(0); run(1);
    msg(0x90, 57, 100); run(4); synth_set_octave(2); run(2); msg(0x80, 57, 0); run(10);
    printf("   octave changed with a key down, then let go: %d voices\n", voices());
    CHECK(voices() == 0);
    synth_set_octave(9); run(1);
    CHECK(synth_octave() == 3);
    synth_set_octave(0); run(1);

    /* 2. chord memory: C minor 7 learned, then one key plays all four, from any root */
    const int8_t m7[4] = { 0, 3, 7, 10 };
    synth_set_chord(m7, 4, true); run(1);
    msg(0x90, 60, 100); run(4);
    int v1 = voices();
    msg(0x90, 65, 100); run(4);
    int v2 = voices();
    msg(0x80, 60, 0); msg(0x80, 65, 0); run(10);
    printf("2. chord m7 on: one key %d voices, two keys %d; let go: %d\n", v1, v2, voices());
    CHECK(v1 == 4 && v2 == 8 && voices() == 0);
    /* the chord turned off while keys are held: their notes still end */
    msg(0x90, 62, 100); run(4); synth_set_chord(NULL, 0, false); run(2);
    msg(0x90, 71, 100); run(4);
    int v3 = voices();
    msg(0x80, 62, 0); msg(0x80, 71, 0); run(10);
    printf("   chord off with a key held, another key: %d voices (4 + 1); let go: %d\n", v3, voices());
    CHECK(v3 == 5 && voices() == 0);
    bool on; int8_t iv[SYNTH_CHORD_MAX];
    CHECK(synth_chord(iv, &on) == 4 && !on && iv[3] == 10);       /* remembered for next time */
    synth_set_chord(NULL, 0, true); run(1);
    CHECK(synth_chord(NULL, &on) == 4 && on);

    /* 3. chord + octave together, and the notes at the top kept in range */
    synth_set_octave(1); run(1);
    msg(0x90, 120, 100); run(4);                                       /* 132+: off the top, dropped */
    int v4 = voices();
    msg(0x80, 120, 0); run(10);
    printf("3. chord and octave +1 at the top of the range: %d voices (none above 127)\n", v4);
    CHECK(v4 == 0 && voices() == 0);
    synth_set_octave(0); run(1);

    /* 4. the arpeggiator plays a one-finger chord */
    set(P_ARP, 32); set(P_ARP_SYNC, 0); run(2);
    msg(0x90, 48, 100); run(200);
    printf("4. chord into the arpeggiator: pattern of %d notes\n", arp_length());
    CHECK(arp_length() == 4);
    msg(0x80, 48, 0); set(P_ARP, 0); run(100);
    CHECK(voices() == 0);

    /* 5. demos aren't changed by either */
    synth_set_octave(2); run(1);
    static const seq_event_t ev[2] = { { 0, 0x90, 57, 100 }, { 2000, 0x80, 57, 0 } };
    seq_play(ev, 2); run(10);
    int vd = voices(), hd = hz();
    run(400);
    printf("5. a demo note with chord on and octave +2: %d voice at %d Hz\n", vd, hd);
    CHECK(vd == 1 && hd >= 218 && hd <= 222);
    synth_set_octave(0); synth_set_chord(NULL, 0, false); run(1);

    /* 6. 64 slots: the new sounds, and saving and loading beyond 32 */
    int used = 0;
    for (int i = 0; i < PATCH_SLOTS; i++) used += patch_used(i);
    printf("6. %d slots, %d with sounds: 33 %s, 34 %s, 35 %s\n", PATCH_SLOTS, used, patch_name(32), patch_name(33), patch_name(34));
    CHECK(PATCH_SLOTS == 64 && used == 36 && !strcmp(patch_name(34), "Dub Chord") && !strcmp(patch_name(36), "Pad Mangle"));
    patch_load(4); run(2);
    set(P_CUTOFF, 33); run(1);
    patch_save(60, "Slot 61 test");
    patch_load(0); run(2);
    patch_load(60); run(2);
    CHECK(engine_param_value(P_CUTOFF) == 33 && !strcmp(patch_name(60), "Slot 61 test"));
    char m[96];
    CHECK(patch_export("/tmp/kb_backup.txt", m, sizeof m) > 0);
    patch_factory_restore(60);                                    /* (empty: no factory sound there) */
    CHECK(!patch_used(60));
    CHECK(patch_import("/tmp/kb_backup.txt", m, sizeof m) > 0);
    printf("   saved to slot 61, through a card backup: %s, \"%s\"\n", m, patch_name(60));
    CHECK(patch_used(60) && !strcmp(patch_name(60), "Slot 61 test"));
    for (int s = 32; s < 35; s++) {
        engine_init(FS); patch_load(s); run(4);
        msg(0x90, 48, 100); msg(0x90, 55, 90);
        double e = 0; float pk = 0;
        for (int b = 0; b < 1000; b++) { synth_render(L, R, D, 64); for (int i = 0; i < 64; i++) { e += L[i] * L[i]; if (fabsf(L[i]) > pk) pk = fabsf(L[i]); } }
        msg(0x80, 48, 0); msg(0x80, 55, 0); run(1500);
        printf("   %2d %-11s rms %.3f peak %.3f\n", s + 1, patch_name(s), sqrt(e / 64000.0), pk);
        CHECK(e > 1.0 && pk <= 1.0f && patch_factory(s));
    }

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
