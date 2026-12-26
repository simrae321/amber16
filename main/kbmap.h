/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/*
 * Keyboards other than the KeyLab: their knobs' CC numbers turned into the KeyLab's, so each knob
 * sets the parameter wanted (the engine knows parameters by the KeyLab's CCs: engine.c s_def).
 *
 * Akai MPK Mini Play mk3 (its factory setting, FAV 1): four knobs in two banks, CC 70-73 (Bank A)
 * and 74-77 (Bank B), become:
 *   Bank A: Cutoff, Resonance, Filter env, LFO > filter
 *   Bank B: Amp attack, Amp decay, Amp sustain, Amp release
 * Everything else (notes, pads, the joystick, other CCs) passes through as it is.
 */
#pragma once
#include <stdbool.h>
#include "midi.h"

/* The keyboard plugged in, by the product name it reports ("" when unplugged). True if it has a map. */
bool kbmap_select(const char *product);

/* Change a message from the keyboard in place, by the map chosen. */
void kbmap_msg(midi_msg_t *m);
