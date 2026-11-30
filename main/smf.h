/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/* Standard MIDI Files (step 12): a .mid file's notes, all tracks together, as the demo player's
 * list. Kept: notes, the sustain pedal, the mod wheel and pitch bend. Left out: the drum channel
 * (10), program changes and the other controllers (they'd change the patch). Plain C. */
#pragma once
#include <stddef.h>
#include "seq.h"

/* Returns how many events (and *out, malloc'd: free() it), or -1 with a reason in msg. */
int smf_parse(const uint8_t *buf, size_t len, seq_event_t **out, char *msg, int cap);
