/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/* The synth: see synth.h. */
#include "synth.h"
#include <string.h>
#include <math.h>
#include "arp.h"
#include "seq.h"
#include "steps.h"
#include "drums.h"

#define QLEN 256                                    /* a power of two */

/* the keyboard's messages */
static midi_msg_t s_q[QLEN];
static volatile uint32_t s_qw, s_qr;

/* the screen's: one parameter each (a patch is P_COUNT of them, each applied in turn) */
typedef struct { uint8_t p, v, mark, part; } set_t;
static set_t s_sq[QLEN];
static volatile uint32_t s_sw, s_sr;

/* ------------------------------------------------------------ the two parts (step 17) */
static synth_parts_t s_cfg = { PARTS_SINGLE, 60, { 0, 0 }, 0, { 0, 0 } }, s_cfg_new;
static volatile int s_cfg_req;
static volatile int s_ui_edit;                      /* the screen's idea of the part being edited */
static uint8_t s_key_parts[128];                    /* where each key's note-on went: its note-off follows */
/* ... and what it played there (step 20): moved by octaves, and a chord's notes, as they were when
 * the key went down, so changing either while keys are held never leaves a note stuck */
static int8_t s_key_shift[ENGINE_PARTS][128];
static uint8_t s_key_nch[128];
static int8_t s_key_iv[128][SYNTH_CHORD_MAX];

/* the keyboard's octave and chord memory (step 20): set by the screen, taken up at the next block */
static int s_oct, s_oct_new;
static int8_t s_chord[SYNTH_CHORD_MAX], s_chord_new[SYNTH_CHORD_MAX];
static int s_chord_n, s_chord_n_new;
static bool s_chord_on, s_chord_on_new;
static volatile int s_kb_req;

static int arp_part(void) { return s_cfg.mode == PARTS_SINGLE ? 0 : 1; }
static void arp_out(uint8_t st, uint8_t d1, uint8_t d2) { engine_midi_part(arp_part(), st, d1, d2); }
static void steps_out(uint8_t st, uint8_t d1, uint8_t d2) { engine_midi_part(arp_part(), st, d1, d2); }

/* a keyboard message (kb: with the octave buttons and chord memory) or the demo player's, to the parts */
static void route_kb(uint8_t status, uint8_t d1, uint8_t d2, bool kb)
{
    uint8_t t = status & 0xF0;
    const int ap = arp_part();
    if (t == 0x90 || t == 0x80) {
        int note = d1 & 0x7F;
        bool on = t == 0x90 && d2;
        uint8_t mask;
        if (on || !s_key_parts[note]) {
            mask = s_cfg.mode == PARTS_SPLIT ? (note < s_cfg.split ? 2 : 1) : s_cfg.mode == PARTS_LAYER ? 3 : 1;
            if (on) s_key_parts[note] = mask;
        } else mask = s_key_parts[note];
        if (!on) s_key_parts[note] = 0;
        if (on) {                                   /* the chord this key plays: just itself, or the one remembered */
            if (kb && s_chord_on && s_chord_n > 0) {
                s_key_nch[note] = (uint8_t)s_chord_n;
                memcpy(s_key_iv[note], s_chord, sizeof(s_chord));
            } else { s_key_nch[note] = 1; s_key_iv[note][0] = 0; }
        }
        const int nch = s_key_nch[note] ? s_key_nch[note] : 1;
        for (int q = 0; q < ENGINE_PARTS; q++) {
            if (!(mask & (1 << q))) continue;
            if (on) s_key_shift[q][note] = (int8_t)(12 * (s_cfg.oct[q] + (kb ? s_oct : 0)));
            for (int c = 0; c < nch; c++) {
                int n2 = note + s_key_shift[q][note] + (nch > 1 ? s_key_iv[note][c] : 0);
                if (n2 < 0 || n2 > 127) continue;
                if (q == ap) arp_midi(status, (uint8_t)n2, d2);  /* passes straight on when its arp is off */
                else engine_midi_part(q, status, (uint8_t)n2, d2);
            }
        }
        return;
    }
    if (t == 0xB0 && d1 == 64) {                    /* the pedal: each part's own */
        for (int q = 0; q < ENGINE_PARTS; q++) {
            if (q == ap) arp_midi(status, d1, d2);
            else engine_midi_part(q, status, d1, d2);
        }
        return;
    }
    if (t == 0xB0 && (d1 == 120 || d1 == 123)) {    /* all off: everything */
        arp_midi(status, d1, d2);
        engine_midi_part(0, status, d1, d2);
        memset(s_key_parts, 0, sizeof(s_key_parts));
        return;
    }
    engine_midi_part(engine_edit_part(), status, d1, d2);   /* knobs to the part being edited; wheel, bend: both */
}
static void route(uint8_t status, uint8_t d1, uint8_t d2) { route_kb(status, d1, d2, false); }

void synth_set_octave(int oct)
{
    s_oct_new = oct < -3 ? -3 : oct > 3 ? 3 : oct;
    __atomic_store_n(&s_kb_req, 1, __ATOMIC_RELEASE);
}
int synth_octave(void) { return __atomic_load_n(&s_kb_req, __ATOMIC_ACQUIRE) ? s_oct_new : s_oct; }
void synth_set_chord(const int8_t *iv, int n, bool on)
{
    if (n > SYNTH_CHORD_MAX) n = SYNTH_CHORD_MAX;
    if (iv && n > 0) {
        memset(s_chord_new, 0, sizeof(s_chord_new));
        memcpy(s_chord_new, iv, (size_t)n);
        s_chord_n_new = n;
    } else if (!iv) { s_chord_n_new = s_chord_n; memcpy(s_chord_new, s_chord, sizeof(s_chord)); }
    s_chord_on_new = on && s_chord_n_new > 0;
    __atomic_store_n(&s_kb_req, 1, __ATOMIC_RELEASE);
}
int synth_chord(int8_t *iv, bool *on)
{
    bool req = __atomic_load_n(&s_kb_req, __ATOMIC_ACQUIRE);
    if (iv) memcpy(iv, req ? s_chord_new : s_chord, SYNTH_CHORD_MAX);
    if (on) *on = req ? s_chord_on_new : s_chord_on;
    return req ? s_chord_n_new : s_chord_n;
}
static void apply_kb(void)
{
    s_oct = s_oct_new;
    memcpy(s_chord, s_chord_new, sizeof(s_chord));
    s_chord_n = s_chord_n_new;
    s_chord_on = s_chord_on_new;
}

static void apply_parts(void)
{
    synth_parts_t old = s_cfg;
    s_cfg = s_cfg_new;
    float b = s_cfg.balance;
    engine_set_part_gain(0, b > 0 ? powf(10.0f, -b / 20.0f) : 1.0f);
    engine_set_part_gain(1, b < 0 ? powf(10.0f, b / 20.0f) : 1.0f);
    engine_set_part_pan(0, s_cfg.pan[0] / 100.0f);           /* step 22 */
    engine_set_part_pan(1, s_cfg.pan[1] / 100.0f);
    if (old.mode != s_cfg.mode) {                   /* the arpeggiator changes part: start clean */
        arp_midi(0xB0, 123, 0);
        engine_midi_part(0, 0xB0, 123, 0);
        memset(s_key_parts, 0, sizeof(s_key_parts));
        arp_set_part(arp_part());
    }
}

void synth_set_parts(const synth_parts_t *p)
{
    s_cfg_new = *p;
    __atomic_store_n(&s_cfg_req, 1, __ATOMIC_RELEASE);
}
void synth_get_parts(synth_parts_t *p) { *p = __atomic_load_n(&s_cfg_req, __ATOMIC_ACQUIRE) ? s_cfg_new : s_cfg; }
void synth_set_edit_part(int part)
{
    if (part < 0 || part >= ENGINE_PARTS) return;
    s_ui_edit = part;
    engine_set_edit_part(part);
}
int synth_edit_part(void) { return s_ui_edit; }

void synth_init(float fs)
{
    s_qw = s_qr = s_sw = s_sr = 0;
    s_ui_edit = 0;
    memset(s_key_parts, 0, sizeof(s_key_parts));
    memset(s_key_nch, 0, sizeof(s_key_nch));
    s_oct = s_oct_new = 0;                          /* step 20 */
    s_chord_n = s_chord_n_new = 0;
    s_chord_on = s_chord_on_new = false;
    engine_init(fs);
    drum_init(fs);                                  /* step 32 */
    arp_init(fs, arp_out);                          /* the keyboard reaches the engine through it (step 8) */
    arp_set_part(arp_part());
    seq_init(fs, route);                            /* the demo player plays as if on the keyboard (step 12) */
    steps_init(fs, steps_out);                      /* the step sequencer plays straight into the engine (step 16) */
    steps_set_drum_out(drum_hit);                   /* and its drum part into the drums (step 34) */
    steps_set_click_out(drum_click);                /* and its metronome (step 35) */
}

void synth_midi(const midi_msg_t *m)
{
    uint32_t w = s_qw;
    if (w - __atomic_load_n(&s_qr, __ATOMIC_ACQUIRE) >= QLEN) return;   /* full: drop (can't happen in practice) */
    s_q[w & (QLEN - 1)] = *m;
    __atomic_store_n(&s_qw, w + 1, __ATOMIC_RELEASE);
}

static bool put_set_part(int part, int p, int v, bool mark)
{
    uint32_t w = s_sw;
    if (w - __atomic_load_n(&s_sr, __ATOMIC_ACQUIRE) >= QLEN) return false;
    s_sq[w & (QLEN - 1)] = (set_t){ (uint8_t)p, (uint8_t)v, mark, (uint8_t)part };
    __atomic_store_n(&s_sw, w + 1, __ATOMIC_RELEASE);
    return true;
}

static bool put_set(int p, int v, bool mark) { return put_set_part(s_ui_edit, p, v, mark); }

void synth_set_param(int p, int v)
{
    if (p >= 0 && p < P_COUNT) put_set(p, v < 0 ? 0 : v > 127 ? 127 : v, true);
}

void synth_load_part(int part, const uint8_t values[P_COUNT])
{
    for (int p = 0; p < P_COUNT; p++)
        if (p != P_VOLUME)                          /* the master volume isn't the patch's (step 13) */
            put_set_part(part, p, values[p] > 127 ? 127 : values[p], false);
}
void synth_load(const uint8_t values[P_COUNT]) { synth_load_part(s_ui_edit, values); }

void synth_set_master(int v) { put_set(P_VOLUME, v < 0 ? 0 : v > 127 ? 127 : v, false); }

/* step 25: the XY pad (two floats, each written whole: the audio task just reads them) */
static float s_pad_x, s_pad_y;
void synth_set_pad(float x, float y) { s_pad_x = x; s_pad_y = y; engine_set_pad(x, y); }
void synth_pad(float *x, float *y) { *x = s_pad_x; *y = s_pad_y; }

void synth_render(float *L, float *R, float *dry, int n)
{
    if (__atomic_exchange_n(&s_cfg_req, 0, __ATOMIC_ACQ_REL)) apply_parts();
    if (__atomic_exchange_n(&s_kb_req, 0, __ATOMIC_ACQ_REL)) apply_kb();
    while (s_sr != __atomic_load_n(&s_sw, __ATOMIC_ACQUIRE)) {
        const set_t *s = &s_sq[s_sr & (QLEN - 1)];
        engine_set_param_part(s->part, s->p, s->v, s->mark);
        __atomic_store_n(&s_sr, s_sr + 1, __ATOMIC_RELEASE);
    }
    while (s_qr != __atomic_load_n(&s_qw, __ATOMIC_ACQUIRE)) {
        const midi_msg_t *m = &s_q[s_qr & (QLEN - 1)];
        if (SYNTH_PAD_DRUMS && m->cable == 0 && drum_midi(m->status, m->d1, m->d2)) {
            if ((m->status & 0xF0) == 0x90 && m->d2)   /* the pads, on channel 10: the drums' (step 32), */
                steps_drum_rec(drum_for_note(m->d1), m->d2);   /* and the sequencer's, with Rec on (step 34) */
        }
        else if (!steps_midi(m->status, m->d1, m->d2))   /* recording into, or transposing, the sequencer (step 16) */
            route_kb(m->status, m->d1, m->d2, true);   /* to Part A, Part B or both (step 17); octave, chord (step 20) */
        __atomic_store_n(&s_qr, s_qr + 1, __ATOMIC_RELEASE);
    }
    for (int k = 0; k + ENGINE_BLOCK <= n; k += ENGINE_BLOCK) {
        seq_tick(ENGINE_BLOCK);
        steps_tick(ENGINE_BLOCK);
        arp_tick(ENGINE_BLOCK);
        engine_render(L + k, R + k, dry ? dry + k : NULL);   /* stereo since the effects (step 5) */
    }
    /* step 32b: fader 9 sets the drums' level too, as the synth's (step 37: whatever its curve), 1.0 being
     * where they were balanced against the synth: the old default, 110 on the old curve, -2.5 dB */
    drum_set_gain(engine_master_gain() * (1.0f / 0.7502f));
    drum_render_add(L, R, n);                       /* step 32: after the effects, centred */
}

void synth_click_render(float *out, int n) { drum_click_render(out, n); }

int synth_active_voices(void) { return engine_active_voices(); }
bool synth_settled(void) { return __atomic_load_n(&s_sr, __ATOMIC_ACQUIRE) == s_sw; }
