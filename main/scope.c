/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/* The oscilloscope's memory: see scope.h. */
#include "scope.h"

static float s_buf[SCOPE_LEN];
static volatile unsigned s_w;               /* samples written so far (wraps) */

void scope_feed(const float *x, int n)
{
    unsigned w = s_w;
    for (int i = 0; i < n; i++) s_buf[(w + i) & (SCOPE_LEN - 1)] = x[i];
    __atomic_store_n(&s_w, w + n, __ATOMIC_RELEASE);
}

void scope_read(float *dst, int n)
{
    if (n > SCOPE_LEN) n = SCOPE_LEN;
    unsigned end = __atomic_load_n(&s_w, __ATOMIC_ACQUIRE);
    for (int i = 0; i < n; i++) dst[i] = s_buf[(end - n + i) & (SCOPE_LEN - 1)];
}
