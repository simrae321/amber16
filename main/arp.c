/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/* The arpeggiator: see arp.h. */
#include "arp.h"
#include <string.h>
#include "engine.h"

/* ------------------------------------------------------------ the settings */
static const char *const s_modes[ARP_MODES] = { "Off", "Up", "Down", "Up & down", "Random", "As played" };
static const char *const s_divs[6] = { "1/4", "1/8", "1/8 triplet", "1/16", "1/16 triplet", "1/32" };
static const float s_div_beats[6] = { 1.0f, 0.5f, 1.0f / 3.0f, 0.25f, 1.0f / 6.0f, 0.125f };

int arp_mode_of(int raw) { return raw * ARP_MODES / 128; }
const char *arp_mode_name(int raw) { return s_modes[arp_mode_of(raw)]; }
int arp_bpm_of(int raw) { return 40 + (raw * 200 + 63) / 127; }
float arp_beats_of(int raw) { return s_div_beats[raw * 6 / 128]; }
const char *arp_div_name(int raw) { return s_divs[raw * 6 / 128]; }
int arp_octaves_of(int raw) { return 1 + raw * 4 / 128; }
int arp_gate_of(int raw) { return 10 + (raw * 90 + 63) / 127; }

/* ------------------------------------------------------------ state */
static arp_out_t s_out;
static float s_fs = 48000.0f;

/* the chord, in the order its notes were pressed */
#define MAXN 32
static uint8_t s_note[MAXN], s_vel[MAXN], s_down[MAXN];   /* s_down: the key is still held */
static int s_n;
static uint8_t s_key[128];              /* every key held now, its velocity (kept with the arp off too) */
static int s_keys_down;
static bool s_pedal, s_was_on, s_latched_chord;

static float s_until_next;              /* samples to the next step */
static float s_gate_left;               /* samples until the sounding note ends */
static int s_playing = -1;              /* the note we've started, -1 none */
static unsigned s_count;                /* steps taken since the pattern started */
static uint32_t s_rand = 1234567u;
static volatile int s_shown_note = -1, s_shown_step, s_shown_len;

/* MIDI clock (step 9) */
static double s_now;                    /* samples since start: arp_tick's clock */
static double s_clk_last = -1.0;        /* when the last tick arrived */
static float s_clk_per;                 /* samples a tick, smoothed */
static int s_ticks;                     /* ticks arrived, not yet acted on */
static unsigned s_phase;                /* ticks since the clock's Start (or since it appeared) */
static bool s_ext;                      /* following the clock now */
static volatile int s_bpm10;

void arp_init(float fs, arp_out_t out)
{
    s_fs = fs;
    s_out = out;
    s_n = 0;
    memset(s_key, 0, sizeof(s_key));
    s_keys_down = 0;
    s_pedal = s_was_on = s_latched_chord = false;
    s_playing = -1;
    s_shown_note = -1;
    s_shown_len = 0;
    s_now = 0.0;
    s_clk_last = -1.0;
    s_clk_per = 0.0f;
    s_ticks = 0;
    s_phase = 0;
    s_ext = false;
    s_bpm10 = 0;
}

static volatile int s_part;                     /* the part it plays (step 17: B in Split and Layer) */
void arp_set_part(int part) { s_part = part; }
static int raw(int p) { return engine_param_value_part(s_part, p); }
static bool on(void) { return arp_mode_of(raw(P_ARP)) != ARP_OFF; }
static bool latch(void) { return raw(P_ARP_LATCH) >= 64; }
static bool sync_auto(void) { return raw(P_ARP_SYNC) >= 64; }
static bool clock_alive(void) { return s_clk_last >= 0.0 && s_now - s_clk_last < 0.3 * s_fs; }

static void stop_note(void)
{
    if (s_playing >= 0) { s_out(0x80, (uint8_t)s_playing, 0); s_playing = -1; }
}

static int find(int note)
{
    for (int i = 0; i < s_n; i++) if (s_note[i] == note) return i;
    return -1;
}
static void drop(int i)
{
    memmove(&s_note[i], &s_note[i + 1], (size_t)(s_n - i - 1));
    memmove(&s_vel[i], &s_vel[i + 1], (size_t)(s_n - i - 1));
    memmove(&s_down[i], &s_down[i + 1], (size_t)(s_n - i - 1));
    s_n--;
}
/* let go of the notes no key, pedal or latch is holding any more */
static void tidy(void)
{
    if (s_pedal || latch()) return;
    for (int i = s_n - 1; i >= 0; i--) if (!s_down[i]) drop(i);
}

static void key_down(uint8_t note, uint8_t vel)
{
    if (s_latched_chord) s_n = 0;                            /* a new chord after one held by latch or pedal */
    s_latched_chord = false;
    bool was_empty = s_n == 0;
    int i = find(note);
    if (i < 0 && s_n < MAXN) { i = s_n++; s_note[i] = note; }
    if (i >= 0) { s_vel[i] = vel; s_down[i] = 1; }
    /* start: after 15 ms, so all of a chord's keys are in (they never land at quite the same moment)
     * and "up" really starts from the bottom */
    if (was_empty && s_n) { s_until_next = 0.015f * s_fs; s_count = 0; }
}

static void key_up(uint8_t note)
{
    int i = find(note);
    if (i >= 0) s_down[i] = 0;
    tidy();
    if (s_keys_down == 0 && s_n) s_latched_chord = true;           /* held by the latch or pedal */
}

void arp_midi(uint8_t status, uint8_t d1, uint8_t d2)
{
    if (status >= 0xF8) {                                   /* MIDI clock: never for the engine */
        if (status == 0xF8) {
            if (s_clk_last >= 0.0) {
                float per = (float)(s_now - s_clk_last);
                if (per <= 0.0f) per = s_clk_per;           /* several in one block: keep the estimate */
                if (s_clk_per <= 0.0f || per > 2.0f * s_clk_per || per < 0.5f * s_clk_per) s_clk_per = per;
                else s_clk_per += (per - s_clk_per) * 0.05f;   /* smooth out USB's jitter */
            }
            s_clk_last = s_now;
            s_ticks++;
        } else if (status == 0xFA) {                        /* Start: the next tick is the downbeat */
            s_phase = 0;
            s_ticks = 0;
            s_count = 0;
        }
        return;
    }
    uint8_t type = status & 0xF0;
    bool note_on = type == 0x90 && d2, note_off = type == 0x80 || (type == 0x90 && !d2);
    /* keep track of the keys whatever the mode, so turning it on mid-chord just works */
    if (note_on) { if (!s_key[d1 & 0x7F]) s_keys_down++; s_key[d1 & 0x7F] = d2; }
    if (note_off && s_key[d1 & 0x7F]) { s_key[d1 & 0x7F] = 0; s_keys_down--; }

    if (type == 0xB0 && (d1 == 120 || d1 == 123)) {          /* panic: forget the keys too (step 10) */
        memset(s_key, 0, sizeof(s_key));
        s_keys_down = 0;
    }
    if (!on()) {
        if (type == 0xB0 && d1 == 64) s_pedal = d2 >= 64;
        s_out(status, d1, d2);
        return;
    }
    if (note_on) { key_down(d1 & 0x7F, d2); return; }
    if (note_off) { key_up(d1 & 0x7F); return; }
    if (type == 0xB0 && d1 == 64) {                          /* the pedal holds the chord */
        s_pedal = d2 >= 64;
        tidy();
        return;
    }
    if (type == 0xB0 && (d1 == 120 || d1 == 123)) {          /* all off: the chord too */
        s_n = 0;
        s_latched_chord = false;
        stop_note();
    }
    s_out(status, d1, d2);
}

/* the pattern's notes, in playing order for the "up" direction */
static int build(uint8_t *seq, uint8_t *vel, int mode)
{
    uint8_t n[MAXN], v[MAXN];
    int k = s_n;
    memcpy(n, s_note, (size_t)k);
    memcpy(v, s_vel, (size_t)k);
    if (mode != ARP_PLAYED)                                  /* by pitch */
        for (int i = 1; i < k; i++)
            for (int j = i; j > 0 && n[j - 1] > n[j]; j--) {
                uint8_t t = n[j]; n[j] = n[j - 1]; n[j - 1] = t;
                t = v[j]; v[j] = v[j - 1]; v[j - 1] = t;
            }
    int len = 0, oct = arp_octaves_of(raw(P_ARP_OCT));
    for (int o = 0; o < oct; o++)
        for (int i = 0; i < k; i++) {
            int note = n[i] + 12 * o;
            if (note > 127) continue;
            seq[len] = (uint8_t)note;
            vel[len++] = v[i];
        }
    return len;
}

static void step(int mode)
{
    uint8_t seq[MAXN * 4], vel[MAXN * 4];
    int len = build(seq, vel, mode);
    stop_note();
    if (!len) { s_shown_len = 0; return; }
    int i;
    unsigned c = s_count++;
    switch (mode) {
    case ARP_DOWN:   i = len - 1 - (int)(c % (unsigned)len); break;
    case ARP_UPDOWN:
        if (len < 2) i = 0;
        else { int p = (int)(c % (unsigned)(2 * len - 2)); i = p < len ? p : 2 * len - 2 - p; }
        break;
    case ARP_RANDOM:
        s_rand = s_rand * 1664525u + 1013904223u;
        i = (int)((s_rand >> 8) % (unsigned)len);
        break;
    default:         i = (int)(c % (unsigned)len); break;       /* up, as played */
    }
    s_playing = seq[i];
    s_out(0x90, seq[i], vel[i] ? vel[i] : 1);
    s_shown_note = seq[i];
    s_shown_step = i + 1;
    s_shown_len = len;
}

void arp_tick(int frames)
{
    bool now_on = on();
    if (now_on != s_was_on) {
        if (now_on) {
            /* the keys held now were sounding directly: stop them, and they become the chord */
            for (int n = 0; n < 128; n++) if (s_key[n]) s_out(0x80, (uint8_t)n, 0);
            if (s_pedal) s_out(0xB0, 64, 0);
            s_n = 0;
            s_latched_chord = false;
            for (int n = 0; n < 128; n++) if (s_key[n]) key_down((uint8_t)n, s_key[n]);
        } else {
            /* back to playing directly: the keys still held sound again */
            stop_note();
            s_n = 0;
            s_shown_len = 0;
            s_shown_note = -1;
            for (int n = 0; n < 128; n++) if (s_key[n]) s_out(0x90, (uint8_t)n, s_key[n]);
            if (s_pedal) s_out(0xB0, 64, 127);
        }
        s_was_on = now_on;
    }
    s_now += frames;
    bool ext = sync_auto() && clock_alive();
    s_bpm10 = clock_alive() && s_clk_per > 0.0f ? (int)(600.0f * s_fs / (24.0f * s_clk_per) + 0.5f) : 0;
    if (!ext) { s_phase += (unsigned)s_ticks; s_ticks = 0; }  /* keep count, for when it takes over */
    if (s_ext && !ext) s_until_next = 0.0f;                 /* the clock stopped: carry on at our own tempo */
    s_ext = ext;
    if (!now_on) { s_phase += (unsigned)s_ticks; s_ticks = 0; return; }
    if (!latch() && !s_pedal) tidy();                        /* latch turned off: let go */
    if (s_n == 0) {
        if (s_playing >= 0) stop_note();
        s_shown_len = 0; s_shown_note = -1;
        s_phase += (unsigned)s_ticks; s_ticks = 0;           /* the grid carries on without us */
        return;
    }

    if (s_playing >= 0) {
        s_gate_left -= (float)frames;
        if (s_gate_left <= 0.0f) stop_note();
    }
    if (ext) {                                              /* steps on the clock's grid */
        int tps = (int)(arp_beats_of(raw(P_ARP_DIV)) * 24.0f + 0.5f);    /* 1/16 = 6 ticks */
        for (; s_ticks > 0; s_ticks--, s_phase++) {
            if (s_phase % (unsigned)tps) continue;
            step(arp_mode_of(raw(P_ARP)));
            s_gate_left = (float)tps * s_clk_per * (float)arp_gate_of(raw(P_ARP_GATE)) / 100.0f;
        }
        return;
    }
    const float step_len = s_fs * 60.0f / (float)arp_bpm_of(raw(P_ARP_TEMPO)) * arp_beats_of(raw(P_ARP_DIV));
    s_until_next -= (float)frames;
    if (s_until_next <= 0.0f) {
        step(arp_mode_of(raw(P_ARP)));
        s_gate_left = step_len * (float)arp_gate_of(raw(P_ARP_GATE)) / 100.0f + s_until_next;
        s_until_next += step_len;
        if (s_until_next < 0.0f) s_until_next = step_len;    /* a tempo jump: don't run to catch up */
    }
}

int arp_note(void) { return s_shown_note; }             /* the last one started, while the pattern runs */
int arp_step(void) { return s_shown_step; }
int arp_length(void) { return s_shown_len; }
int arp_clock_bpm10(void) { return s_bpm10; }
bool arp_following_clock(void) { return s_ext; }
