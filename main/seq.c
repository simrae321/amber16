/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/* The demo player: see seq.h. */
#include "seq.h"
#include <string.h>

static seq_out_t s_out;
static float s_fs = 48000.0f;

/* asked for by the screen; taken up by seq_tick */
static const seq_event_t *volatile s_req_ev;
static volatile int s_req_n;
static volatile int s_req;                      /* 0 nothing, 1 play, 2 stop */

/* playing (the engine's task only, except the volatile words the screen reads) */
static const seq_event_t *s_ev;
static int s_n, s_i;
static double s_now_ms;
static volatile bool s_on;
static volatile uint32_t s_pos, s_len;
static volatile uint8_t s_keys[128];
static bool s_pedal;

void seq_init(float fs, seq_out_t out)
{
    s_fs = fs;
    s_out = out;
    s_on = false;
    s_req = 0;
    memset((void *)s_keys, 0, sizeof(s_keys));
}

static void silence(void)
{
    for (int k = 0; k < 128; k++)
        if (s_keys[k]) { s_out(0x80, (uint8_t)k, 0); s_keys[k] = 0; }
    if (s_pedal) { s_out(0xB0, 64, 0); s_pedal = false; }
    s_out(0xE0, 0, 64);                         /* pitch bend back to the middle */
}

void seq_play(const seq_event_t *ev, int n)
{
    s_req_ev = ev;
    s_req_n = n;
    __atomic_store_n(&s_req, 1, __ATOMIC_RELEASE);
}
void seq_stop(void) { __atomic_store_n(&s_req, 2, __ATOMIC_RELEASE); }
bool seq_playing(void) { return s_on || __atomic_load_n(&s_req, __ATOMIC_ACQUIRE) == 1; }
uint32_t seq_pos_ms(void) { return s_pos; }
uint32_t seq_len_ms(void) { return s_len; }
uint8_t seq_key(int note) { return note >= 0 && note < 128 ? s_keys[note] : 0; }

void seq_tick(int frames)
{
    int req = __atomic_exchange_n(&s_req, 0, __ATOMIC_ACQ_REL);
    if (req) {
        if (s_on) silence();
        s_on = false;
        if (req == 1 && s_req_ev && s_req_n > 0) {
            s_ev = s_req_ev;
            s_n = s_req_n;
            s_i = 0;
            s_now_ms = 0.0;
            s_len = s_ev[s_n - 1].ms;
            s_pos = 0;
            s_on = true;
        }
    }
    if (!s_on) return;
    s_now_ms += 1000.0 * (double)frames / (double)s_fs;
    while (s_i < s_n && (double)s_ev[s_i].ms <= s_now_ms) {
        const seq_event_t *e = &s_ev[s_i++];
        uint8_t t = e->status & 0xF0;
        if (t == 0x90 && e->d2) s_keys[e->d1 & 0x7F] = e->d2;
        else if (t == 0x80 || t == 0x90) s_keys[e->d1 & 0x7F] = 0;
        else if (t == 0xB0 && e->d1 == 64) s_pedal = e->d2 >= 64;
        s_out(e->status, e->d1, e->d2);
    }
    s_pos = (uint32_t)s_now_ms;
    if (s_i >= s_n) { silence(); s_on = false; }
}
