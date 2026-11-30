/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/* The step sequencer: see steps.h. */
#include "steps.h"
#include "drums.h"                             /* step 34: the drums' numbers, for the starting patterns */
#include <string.h>
#include <stddef.h>

/* step 34: the drums were added at the end, so a pattern saved before them is exactly the start of one */
_Static_assert(offsetof(pattern_t, drums) == STEPS_PATTERN_V1_SIZE, "a step 16 pattern must be the start of one");

static steps_out_t s_out;
static steps_drum_out_t s_drum_out;             /* step 34 */
static uint16_t s_drum_skip;
static steps_click_out_t s_click_out;           /* step 35 */
static volatile int s_count;                    /* step 38: count-in steps (16ths) still to come after this one */
static volatile bool s_counting;                /* step 38: counting in (the step now is a count-in one) */
#define COUNT_STEPS 16                          /* one bar of four beats */
static volatile bool s_metro;                    /* drums just recorded into the coming step: heard already */
static float s_fs = 48000.0f;
static pattern_t s_pat[STEPS_PATTERNS];
static volatile int s_sel, s_next = -1;         /* the pattern, and one waiting for the next bar */
static volatile bool s_play_req, s_stop_req, s_playing, s_rec, s_trans_mode;
static volatile int s_pos = -1, s_cursor;
static volatile int s_transpose;
static volatile uint32_t s_dirty;
static volatile unsigned s_changes;
static volatile uint8_t s_keys[128];

static float s_until;                           /* samples to the next step */
static float s_gate_left;
static int s_sounding = -1;                     /* the note we've started */
static bool s_slid;                             /* it's being held into the next step */
static int s_step_len_now;                      /* samples in the step playing (for live recording) */
static float s_step_age;

void steps_init(float fs, steps_out_t out)
{
    s_fs = fs;
    s_out = out;
    s_playing = s_rec = s_trans_mode = false;
    s_pos = -1;
    s_sounding = -1;
    memset((void *)s_keys, 0, sizeof(s_keys));
    steps_defaults();
}

/* step 34: a drum part for a starting pattern, one string a drum: x a hit, X accented, anything else a rest */
static void drums_fill(pattern_t *p, int drum, const char *hits)
{
    for (int i = 0; i < 16 && hits[i]; i++) {
        uint16_t bit = (uint16_t)(1u << drum);
        if (hits[i] == 'x' || hits[i] == 'X') p->drums[i] |= bit;
        if (hits[i] == 'X') p->drum_acc[i] |= bit;
    }
}

/* note names to numbers, for writing the starting patterns */
static uint8_t nn(const char *s)
{
    static const int base[7] = { 9, 11, 0, 2, 4, 5, 7 };   /* A B C D E F G */
    int n = base[s[0] - 'A'], i = 1;
    if (s[i] == '#') { n++; i++; }
    else if (s[i] == 'b') { n--; i++; }
    return (uint8_t)(n + 12 * (s[i] - '0' + 1));
}
static void fill(pattern_t *p, int bpm, int swing, const char *const notes[16], const char *flags)
{
    p->len = 16; p->bpm = (uint8_t)bpm; p->gate = 50; p->swing = (uint8_t)swing;
    memset(p->drums, 0, sizeof(p->drums));
    memset(p->drum_acc, 0, sizeof(p->drum_acc));
    for (int i = 0; i < 16; i++) {
        if (!notes[i]) { p->s[i] = (step_t){ 48, 0 }; continue; }
        uint8_t f = ST_ON;
        if (flags[i] == 'a' || flags[i] == 'b') f |= ST_ACCENT;
        if (flags[i] == 's' || flags[i] == 'b') f |= ST_SLIDE;
        p->s[i] = (step_t){ nn(notes[i]), f };
    }
}
void steps_defaults(void)
{
    /* 1: an acid line (try it on 17 Acid Bass, Voices: Legato); 2: a swung bass for 10 Ladder Bass */
    static const char *const acid[16] = { "A1", "A1", "A2", 0, "G1", "A1", "C2", "A1", "A1", "E2", 0, "D2", "A1", "G1", "A2", "C2" };
    fill(&s_pat[0], 124, 50, acid, "a.a..s.aa..a.sa.");
    static const char *const bass[16] = { "E1", 0, "E2", "E1", 0, "G1", "A1", 0, "E1", 0, "B1", "D2", 0, "B1", "A1", "G1" };
    fill(&s_pat[1], 100, 58, bass, "a..s.a.....as..s");
    /* step 34: drums for both */
    drums_fill(&s_pat[0], DRUM_KICK, "X...x...X...x...");
    drums_fill(&s_pat[0], DRUM_CLAP, "....X.......X...");
    drums_fill(&s_pat[0], DRUM_HAT_CLOSED, "x.x.x.x.x.x.x.x.");
    drums_fill(&s_pat[0], DRUM_HAT_OPEN, "..............x.");
    drums_fill(&s_pat[1], DRUM_KICK, "X......x..X.....");
    drums_fill(&s_pat[1], DRUM_SNARE, "....X.......X...");
    drums_fill(&s_pat[1], DRUM_HAT_CLOSED, "x.x.x.x.x.x.x.xx");
    drums_fill(&s_pat[1], DRUM_RIM, "...x......x....x");
    drums_fill(&s_pat[1], DRUM_COWBELL, "..x...x...x...x.");
    static const char *const none[16] = { 0 };
    for (int i = 2; i < STEPS_PATTERNS; i++) fill(&s_pat[i], 120, 50, none, "................");
    s_changes++;
}

pattern_t *steps_pattern(int i) { return &s_pat[i < 0 ? 0 : i >= STEPS_PATTERNS ? STEPS_PATTERNS - 1 : i]; }
void steps_edited(int i) { s_dirty |= 1u << i; s_changes++; }
int steps_selected(void) { return s_sel; }
bool steps_playing(void) { return s_playing || s_play_req; }
int steps_pos(void) { return s_pos; }
bool steps_recording(void) { return s_rec; }
int steps_cursor(void) { return s_cursor; }
bool steps_transposing(void) { return s_trans_mode; }
int steps_transpose(void) { return s_transpose; }
uint8_t steps_key(int n) { return n >= 0 && n < 128 ? s_keys[n] : 0; }
uint32_t steps_dirty(void) { return s_dirty; }
void steps_clean(uint32_t bits) { s_dirty &= ~bits; }
unsigned steps_changes(void) { return s_changes; }

void steps_select(int i)
{
    if (i < 0 || i >= STEPS_PATTERNS) return;
    if (s_playing) s_next = i;
    else { s_sel = i; s_cursor = 0; }
    s_changes++;
}
void steps_play(bool on) { if (on) s_play_req = true; else s_stop_req = true; s_changes++; }
void steps_record(bool on) { s_rec = on; s_changes++; }
void steps_set_cursor(int i) { s_cursor = i < 0 ? 0 : i >= STEPS_MAX ? STEPS_MAX - 1 : i; s_changes++; }
void steps_transpose_mode(bool on) { s_trans_mode = on; if (!on) s_transpose = 0; s_changes++; }

void steps_set_drum_out(steps_drum_out_t out) { s_drum_out = out; }
void steps_set_click_out(steps_click_out_t out) { s_click_out = out; }
void steps_metronome(bool on) { s_metro = on; s_changes++; }
bool steps_metronome_on(void) { return s_metro; }
int steps_count_in(void)
{
    if (s_counting) return (COUNT_STEPS - 1 - s_count) / 4 + 1;
    return s_playing && s_count ? 1 : 0;              /* (just pressed: the first click is coming) */
}

/* step 38: during the count-in, where a recorded note or hit goes: step 0 in its last half beat, else nowhere */
static bool count_in_slot(int *i)
{
    if (s_counting && s_count == 0 && s_step_age >= 0.5f * s_step_len_now) { *i = 0; return true; }
    return false;
}

void steps_drum_rec(int drum, uint8_t vel)
{
    if (!s_rec || drum < 0 || drum > 15 || !vel) return;
    pattern_t *p = &s_pat[s_sel];
    int i = s_cursor % p->len;
    uint16_t bit = (uint16_t)(1u << drum);
    if (s_playing && (s_counting || s_count)) {             /* step 38: counting in */
        if (!count_in_slot(&i)) return;
        s_drum_skip |= bit;                                 /* it's sounding now: not again on the 1 */
    } else if (s_playing && s_pos >= 0) {                   /* live: the nearest step */
        bool next = s_step_age >= 0.5f * s_step_len_now;
        i = (next ? s_pos + 1 : s_pos) % p->len;
        if (next) s_drum_skip |= bit;                       /* it's sounding now: don't play it twice */
    }
    p->drums[i] |= bit;
    if (vel >= 110) p->drum_acc[i] |= bit; else p->drum_acc[i] &= (uint16_t)~bit;   /* hard: accented */
    steps_edited(s_sel);
}

static void note_off(void)
{
    if (s_sounding >= 0) { s_out(0x80, (uint8_t)s_sounding, 0); s_keys[s_sounding] = 0; s_sounding = -1; }
    s_slid = false;
}

bool steps_midi(uint8_t status, uint8_t d1, uint8_t d2)
{
    uint8_t t = status & 0xF0;
    bool on = t == 0x90 && d2;
    bool off = t == 0x80 || (t == 0x90 && !d2);
    if (s_playing && s_trans_mode && (on || off)) {         /* the keys move the pattern instead */
        if (on) { s_transpose = (int)d1 - 60; s_changes++; }
        return true;
    }
    if (s_rec && on) {
        pattern_t *p = &s_pat[s_sel];
        int i = s_cursor % p->len;
        if (s_playing && (s_counting || s_count)) {          /* step 38: counting in */
            if (!count_in_slot(&i)) return false;
        } else if (s_playing && s_pos >= 0)                  /* live: the nearest step */
            i = (s_step_age < 0.5f * s_step_len_now ? s_pos : s_pos + 1) % p->len;
        p->s[i].note = d1;
        p->s[i].flags = (uint8_t)(ST_ON | (d2 >= 110 ? ST_ACCENT : 0));   /* a hard press: accented */
        if (!s_playing) s_cursor = (i + 1) % p->len;
        steps_edited(s_sel);
    }
    return false;
}

static float step_len(const pattern_t *p, int pos)
{
    float pair = 2.0f * s_fs * 60.0f / (float)(p->bpm ? p->bpm : 120) / 4.0f;   /* two 16ths */
    float sw = (p->swing < 50 ? 50 : p->swing > 75 ? 75 : p->swing) / 100.0f;
    return (pos % 2 == 0) ? pair * sw : pair * (1.0f - sw);
}

void steps_tick(int frames)
{
    if (s_stop_req) {
        s_stop_req = s_play_req = false;
        note_off();
        s_playing = false;
        s_pos = -1;
        s_next = -1;
        s_count = 0;                                        /* step 38 */
        s_counting = false;
        s_changes++;
    }
    if (s_play_req) {
        s_play_req = false;
        s_playing = true;
        s_pos = -1;
        s_until = 0.0f;
        s_drum_skip = 0;
        s_count = s_rec ? COUNT_STEPS : 0;                  /* step 38: recording: count in first */
        s_counting = false;
        s_changes++;
    }
    if (!s_playing) return;
    s_step_age += (float)frames;
    if (s_sounding >= 0 && !s_slid) {
        s_gate_left -= (float)frames;
        if (s_gate_left <= 0.0f) note_off();
    }
    s_until -= (float)frames;
    if (s_until > 0.0f) return;

    /* the next step */
    pattern_t *p = &s_pat[s_sel];
    if (s_count) {                                          /* step 38: a count-in step: a click each beat */
        int k = COUNT_STEPS - s_count;
        s_counting = true;
        if (k % 4 == 0 && s_click_out) s_click_out(k == 0);
        s_count--;
        float len = s_fs * 60.0f / (float)(p->bpm ? p->bpm : 120) / 4.0f;   /* straight 16ths */
        s_step_len_now = (int)len;
        s_step_age = 0.0f;
        s_until += len;
        if (s_until < 0.0f) s_until = len;
        s_changes++;
        return;
    }
    int pos = s_pos + 1;
    if (pos >= p->len || pos >= STEPS_MAX) {
        pos = 0;
        if (s_next >= 0) { s_sel = s_next; s_next = -1; p = &s_pat[s_sel]; }
    }
    s_counting = false;                                     /* step 38: (the count-in is over) */
    s_pos = pos;
    float len = step_len(p, pos);
    s_step_len_now = (int)len;
    s_step_age = 0.0f;
    if (s_metro && s_click_out && pos % 4 == 0) s_click_out(pos == 0);   /* step 35: the metronome, on the beat */
    if (s_drum_out) {                                       /* step 34: the drums, first */
        uint16_t d = p->drums[pos] & (uint16_t)~s_drum_skip;
        for (int k = 0; d; k++, d >>= 1)
            if (d & 1) s_drum_out(k, (p->drum_acc[pos] >> k) & 1 ? 127 : 90);
    }
    s_drum_skip = 0;
    const step_t *st = &p->s[pos];
    int prev = s_sounding;
    bool slid = s_slid;
    if (st->flags & ST_ON) {
        int n = st->note + s_transpose;
        n = n < 0 ? 0 : n > 127 ? 127 : n;
        uint8_t vel = (st->flags & ST_ACCENT) ? 127 : 90;
        if (prev >= 0 && !slid) note_off(), prev = -1;
        if (prev == n) {                                    /* slid into the same note: just hold on */
            s_keys[n] = vel;
        } else {
            s_out(0x90, (uint8_t)n, vel);                   /* the new note first: a legato patch glides */
            s_keys[n] = vel;
            if (prev >= 0) { s_out(0x80, (uint8_t)prev, 0); s_keys[prev] = 0; }
        }
        s_sounding = n;
        s_slid = (st->flags & ST_SLIDE) != 0;
        s_gate_left = len * (float)(p->gate < 10 ? 10 : p->gate > 100 ? 100 : p->gate) / 100.0f;
        if (s_gate_left > len - 32.0f && !s_slid) s_gate_left = len - 32.0f;   /* a gap before the next */
    } else if (prev >= 0) note_off();                       /* a rest ends a slide too */
    s_until += len;
    if (s_until < 0.0f) s_until = len;
    s_changes++;
}
