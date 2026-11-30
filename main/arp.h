/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/*
 * The arpeggiator (step 8), between the keyboard and the engine, on the engine's own task.
 * Plain C, so it can be tested on a PC.
 *
 * Every keyboard message comes through arp_midi(). With the arpeggiator off, they go straight on to
 * the engine. With it on, the keys held make a chord, and the arpeggiator plays its notes one at a
 * time, in time: up, down, up and down, at random, or in the order they were pressed, over 1-4
 * octaves, at a tempo and note length from the patch (P_ARP_*).
 *   - Latch: let go of the keys and it keeps playing; the next chord replaces it.
 *   - The sustain pedal holds the chord the same way while it's down (it isn't passed to the engine
 *     while the arpeggiator runs).
 *   - Sync (step 9): with "Clock (auto)", while MIDI clock arrives (24 ticks a beat) the steps follow
 *     it, on its grid (a 1/16 step = 6 ticks), and a Start message puts the pattern back to its
 *     first note on the next downbeat; when the clock stops for 0.3 s, the patch's own tempo takes over.
 */
#pragma once
#include <stdint.h>
#include <stdbool.h>

typedef void (*arp_out_t)(uint8_t status, uint8_t d1, uint8_t d2);

void arp_init(float sample_rate, arp_out_t out);
void arp_midi(uint8_t status, uint8_t d1, uint8_t d2);  /* any channel message from the keyboard */
void arp_tick(int frames);                              /* before each block is rendered */
void arp_set_part(int part);                            /* whose settings it follows (step 17) */

/* the settings, from their 0..127 values (shared with the engine's text for the screen) */
enum { ARP_OFF, ARP_UP, ARP_DOWN, ARP_UPDOWN, ARP_RANDOM, ARP_PLAYED, ARP_MODES };
int arp_mode_of(int raw);
const char *arp_mode_name(int raw);
int arp_bpm_of(int raw);                                /* 40..240 */
float arp_beats_of(int raw);                            /* a step, in beats: 1/4 note = 1 */
const char *arp_div_name(int raw);
int arp_octaves_of(int raw);                            /* 1..4 */
int arp_gate_of(int raw);                               /* 10..100 % */

/* for the screen (safe to read from another task: single words) */
int arp_note(void);                                     /* the note of the current step, -1 none */
int arp_step(void);                                     /* its place in the pattern, 1.. */
int arp_length(void);                                   /* the pattern's length, 0 = not playing */
int arp_clock_bpm10(void);                              /* the MIDI clock's tempo x 10, 0 = no clock */
bool arp_following_clock(void);                         /* the steps are following it now */
