/*
 * The MPK Mini Play mk3's knobs, as it sends them (General MIDI CCs, its EQ as NRPNs), mapped to the
 * parameters wanted (kbmap.c), through the engine.
 *   cc -O2 -I../main kbmap_test.c ../main/kbmap.c ../main/engine.c ../main/fx.c ../main/arp.c -lm -o kbmap_test && ./kbmap_test
 */
#include "kbmap.h"
#include "engine.h"
#include <stdio.h>

static int fails;
static void check(bool ok, const char *what) { if (!ok) { printf("FAIL: %s\n", what); fails++; } }

static int turn(int cc, int v)                  /* a CC, through the map, into the engine */
{
    midi_msg_t m = { .cable = 0, .status = 0xB0, .d1 = (uint8_t)cc, .d2 = (uint8_t)v };
    kbmap_msg(&m);
    engine_midi(m.status, m.d1, m.d2);
    return m.d1;
}

/* knob k (0-3 Bank A, 4-7 Bank B) as the MPK sends it: a CC, or for B3 and B4 (its EQ) an NRPN */
static void knob(int k, int v)
{
    static const int cc[6] = { 74, 71, 91, 93, 73, 72 };
    if (k < 6) { turn(cc[k], v); return; }
    turn(99, 55);
    turn(98, k == 6 ? 0 : 3);
    turn(6, v);
}

int main(void)
{
    engine_init(48000);
    /* the MPK: Bank A Cutoff, Resonance, Filter env, LFO > filter; Bank B the amp envelope */
    check(kbmap_select("MPK mini Play mk3"), "the MPK Mini Play mk3 is known");
    static const int want[8] = { P_CUTOFF, P_RESO, P_FENV, P_LFO_FILTER, P_AMP_A, P_AMP_D, P_AMP_S, P_AMP_R };
    for (int k = 0; k < 8; k++) {
        const int v = 10 + 13 * k;
        knob(k, v);
        char b[64];
        snprintf(b, sizeof(b), "MPK knob %c%d sets %s", k < 4 ? 'A' : 'B', k % 4 + 1, engine_param_name(want[k]));
        check(engine_param_value(want[k]) == v, b);
        printf("knob %c%d -> %s = %d\n", k < 4 ? 'A' : 'B', k % 4 + 1, engine_param_name(want[k]), engine_param_value(want[k]));
    }
    check(turn(1, 50) == 1 && turn(64, 127) == 64 && turn(70, 5) == 70, "other CCs pass through");
    turn(98, 9);
    check(turn(6, 5) == 6, "data entry for another NRPN passes through");
    midi_msg_t n = { .status = 0x90, .d1 = 72, .d2 = 100 };
    kbmap_msg(&n);
    check(n.d1 == 72, "notes pass through (note 72 isn't a CC)");
    /* the KeyLab and other keyboards, and unplugged: as they are */
    check(!kbmap_select("KeyLab Essential 49 mk3"), "the KeyLab has no map");
    check(turn(71, 3) == 71 && turn(74, 9) == 74, "the KeyLab's CCs as they are");
    check(kbmap_select("MPK MINI PLAY") && !kbmap_select("") && !kbmap_select("MPK mini 3"), "names: any case; others not");
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
