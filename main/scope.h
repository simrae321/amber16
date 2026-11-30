/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/*
 * The oscilloscope's memory (step 4): the last SCOPE_LEN samples played (85 ms at 48 kHz).
 * The audio task feeds it; the screen reads it. One writer, one reader, no lock: a frame read while
 * a block arrives can be one block out, which no one can see.
 */
#pragma once

#define SCOPE_LEN 4096                      /* a power of two */

void scope_feed(const float *x, int n);     /* the audio task, after each block */
void scope_read(float *dst, int n);         /* the newest n (≤ SCOPE_LEN) samples, oldest first */
