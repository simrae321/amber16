/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/*
 * The screen (milestone 1): everything the keyboard sends, so we can see what its keys, wheels,
 * knobs, faders and pads do before mapping them to the synth.
 *   - whether the keyboard is connected, and its name;
 *   - a 5-octave keyboard lighting the keys held;
 *   - each control as a bar, by controller number, in the order they're first moved;
 *   - pitch bend, mod wheel, sustain pedal and pressure;
 *   - the last messages, in words;
 *   - the speaker volume (touch), the voices sounding, the sound queue and how busy the audio is.
 */
#pragma once
#include "midi.h"

void ui_start(void);                    /* build the screen (call with the display running) */
void ui_midi(const midi_msg_t *m);      /* a message from the keyboard (any task) */
