/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/* The sound engine: see engine.h. */
#include "engine.h"
#include "fx.h"
_Static_assert(ENGINE_BLOCK <= FX_MAX_BLOCK, "the effects' buffers are one engine block");
#include "arp.h"
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define PI_F 3.14159265f
#define TWO_PI_F 6.28318531f

/* ------------------------------------------------------------ envelopes */
typedef enum { ENV_IDLE, ENV_ATTACK, ENV_DECAY, ENV_SUSTAIN, ENV_RELEASE } env_stage_t;

typedef struct { float a, d, s, r; } adsr_t;            /* seconds, sustain 0..1 */
typedef struct { float a_inc, d_coef, s, r_coef; } adsr_coef_t;
typedef struct { env_stage_t stage; float level; } env_t;

/* ------------------------------------------------------------ the parts (step 17)
 * Two complete sets of settings, A and B, each with what's worked out from them. The code below
 * was written for one; it reaches the part it's working on through P (one for each task, so the
 * screen's task reading settings never sees the engine's task's choice), and the names it always
 * used (s_raw, s_cutoff ...) now mean that part's. */
typedef struct {
    uint8_t raw[P_COUNT];
    adsr_coef_t amp_c, filt_c;
    int w1, w2, ftype;
    float pw, pwm, sub, noise, kl;
    float wheel_filt, wheel_wah, at_vib, at_filt, at_wah;
    float cutoff, k, fenv, keytrack, l1, l2, detune_ratio, lfo_hz, lfo_filt, glide_coef, master;
    float bend_semis, vib_max;
    float sh, lfo_ph, last_pitch;
    uint32_t lfo_rand;                          /* the random LFO's own generator */
    int mode, uni;
    float uni_semis;
    uint8_t held[16], held_vel[16];
    int nheld;
    bool pedal;
    float gain;                                 /* the balance between the parts */
    float dsend, rsend, dsend_now, rsend_now;   /* its sends to the delay and reverb, and as they move */
    /* step 18: LFO 2 (each voice runs its own; this one runs free, for voices to start from) and
     * the matrix's routes in use */
    float lfo2_hz, lfo2_fade_inv, mixm, reso;
    int lfo2_shape;
    bool lfo2_key;
    float lfo2_ph, lfo2_sh, lfo2_prev;
    uint32_t lfo2_rand;
    int nmod;
    uint8_t mod_src[MOD_SLOTS], mod_dst[MOD_SLOTS];
    float mod_amt[MOD_SLOTS];                   /* already scaled to the destination's units */
    /* step 19 */
    float pan;                                  /* step 22: -1 (left) .. +1 (right) */
    float pan_l, pan_r, pan_l_now, pan_r_now;   /* its gains for each side, and as they move */
    bool sync, drive_hard;
    float ring;                                 /* the ring modulator's level in the mix */
    float drive;                                /* 0..1, 0 = off */
} part_t;
static part_t s_part[ENGINE_PARTS];
static __thread part_t *P = &s_part[0];
#define PI_ ((int)(P - s_part))
#define s_raw P->raw
#define s_amp_c P->amp_c
#define s_filt_c P->filt_c
#define s_w1 P->w1
#define s_w2 P->w2
#define s_ftype P->ftype
#define s_pw P->pw
#define s_pwm P->pwm
#define s_sub P->sub
#define s_noise P->noise
#define s_kl P->kl
#define s_wheel_filt P->wheel_filt
#define s_wheel_wah P->wheel_wah
#define s_at_vib P->at_vib
#define s_at_filt P->at_filt
#define s_at_wah P->at_wah
#define s_cutoff P->cutoff
#define s_k P->k
#define s_fenv P->fenv
#define s_keytrack P->keytrack
#define s_l1 P->l1
#define s_l2 P->l2
#define s_detune_ratio P->detune_ratio
#define s_lfo_hz P->lfo_hz
#define s_lfo_filt P->lfo_filt
#define s_glide_coef P->glide_coef
#define s_master P->master
#define s_bend_semis P->bend_semis
#define s_vib_max P->vib_max
#define s_sh P->sh
#define s_lfo_ph P->lfo_ph
#define s_last_pitch P->last_pitch
#define s_mode P->mode
#define s_uni P->uni
#define s_uni_semis P->uni_semis
#define s_held P->held
#define s_held_vel P->held_vel
#define s_nheld P->nheld
#define s_pedal P->pedal
static volatile int s_edit;                     /* the part the screen and the KeyLab's controls change */
static uint8_t s_volume = 110;                  /* the master volume (fader 9): one for both (step 13) */

/* tick_hz: how often env_tick is called (the sample rate, or the block rate). */
static void adsr_coefs(adsr_coef_t *c, const adsr_t *t, float tick_hz)
{
    c->a_inc = 1.0f / fmaxf(t->a * tick_hz, 1.0f);           /* linear attack */
    /* decay and release are exponential, down 60 dB after the given time */
    c->d_coef = 1.0f - expf(-6.9f / fmaxf(t->d * tick_hz, 1.0f));
    c->r_coef = 1.0f - expf(-6.9f / fmaxf(t->r * tick_hz, 1.0f));
    c->s = t->s;
}

static inline float env_tick(env_t *e, const adsr_coef_t *c)
{
    switch (e->stage) {
    case ENV_ATTACK:
        e->level += c->a_inc;
        if (e->level >= 1.0f) { e->level = 1.0f; e->stage = ENV_DECAY; }
        break;
    case ENV_DECAY:
        e->level += (c->s - e->level) * c->d_coef;
        if (fabsf(e->level - c->s) < 1e-4f) { e->level = c->s; e->stage = ENV_SUSTAIN; }
        break;
    case ENV_SUSTAIN:
        e->level = c->s;                                     /* follows sustain changes */
        break;
    case ENV_RELEASE:
        e->level -= e->level * c->r_coef;
        if (e->level < 1e-4f) { e->level = 0.0f; e->stage = ENV_IDLE; }
        break;
    case ENV_IDLE:
        break;
    }
    return e->level;
}

/* ------------------------------------------------------------ the parameters */
typedef struct {
    uint8_t cc;
    const char *name;
    uint8_t initial;            /* the sound before any control is moved */
} param_def_t;

static const param_def_t s_def[P_COUNT] = {
    [P_CUTOFF]     = { 74, "Cutoff",         66 },   /* 900 Hz */
    [P_RESO]       = { 71, "Resonance",      44 },
    [P_FENV]       = { 76, "Filter env",     64 },   /* +3 octaves */
    [P_KEYTRACK]   = { 77, "Key track",      64 },   /* 50 % */
    [P_MIX]        = { 93, "Osc 1 / osc 2",  56 },
    [P_DETUNE]     = { 18, "Detune",         47 },   /* 7 cents */
    [P_LFO_RATE]   = { 19, "LFO rate",       96 },   /* 5.5 Hz */
    [P_LFO_FILTER] = { 16, "LFO > filter",    0 },
    [P_GLIDE]      = { 17, "Glide",           0 },
    [P_AMP_A]      = { 73, "Amp attack",     24 },   /* 5 ms */
    [P_AMP_D]      = { 75, "Amp decay",      70 },   /* 0.3 s */
    [P_AMP_S]      = { 79, "Amp sustain",    89 },   /* 70 % */
    [P_AMP_R]      = { 72, "Amp release",    70 },
    [P_FLT_A]      = { 80, "Filter attack",  24 },
    [P_FLT_D]      = { 81, "Filter decay",   75 },   /* 0.4 s */
    [P_FLT_S]      = { 82, "Filter sustain", 25 },   /* 20 % */
    [P_FLT_R]      = { 83, "Filter release", 70 },
    [P_VOLUME]     = { 85, "Master vol",    123 },   /* not part of a patch (step 13); step 37: -2.3 dB, as loud as */
                                                         /*   before (the synth itself starts at -30 dB: patch.c) */
    /* the "More" page (step 3): no controls of their own */
    [P_LFO_SHAPE]  = {  0, "LFO shape",       0 },   /* sine */
    [P_BEND_RANGE] = {  0, "Bend range",     12 },   /* 2 semitones */
    [P_VEL_AMP]    = {  0, "Vel > loudness",127 },
    [P_VEL_FILTER] = {  0, "Vel > filter",    0 },
    [P_OSC2_OCT]   = {  0, "Osc 2 octave",   64 },   /* same as osc 1 */
    [P_VIB_DEPTH]  = {  0, "Wheel > vibrato",32 },   /* half a semitone with the mod wheel up */
    /* the FX page (step 5): all off to start with */
    [P_CHORUS]      = { 0, "Chorus",          0 },
    [P_CHORUS_RATE] = { 0, "Chorus rate",    52 },   /* 0.5 Hz */
    [P_DLY_TIME]    = { 0, "Delay time",     90 },   /* 0.43 s */
    [P_DLY_FB]      = { 0, "Delay repeats",  50 },
    [P_DLY_LEVEL]   = { 0, "Delay level",     0 },
    [P_REV_TIME]    = { 0, "Reverb time",    60 },   /* 1.6 s */
    [P_REV_TONE]    = { 0, "Reverb tone",    70 },   /* 4.7 kHz */
    [P_REV_LEVEL]   = { 0, "Reverb level",    0 },
    /* the Osc page (step 6): as the sound was before it */
    [P_OSC1_WAVE]   = { 0, "Osc 1 wave",      0 },   /* saw */
    [P_OSC2_WAVE]   = { 0, "Osc 2 wave",     64 },   /* pulse */
    [P_PW]          = { 0, "Pulse width",     0 },   /* 50 %: square */
    [P_PWM]         = { 0, "LFO > width",     0 },
    [P_SUB]         = { 0, "Sub osc",         0 },
    [P_NOISE]       = { 0, "Noise",           0 },
    [P_FILTER_TYPE] = { 0, "Filter type",     0 },   /* 12 dB low-pass */
    /* the mod wheel and aftertouch (step 7): nothing more than before to start with */
    [P_WHEEL_FILTER] = { 0, "Wheel > filter", 0 },
    [P_WHEEL_WAH]    = { 0, "Wheel > wah",    0 },
    [P_AT_VIB]       = { 0, "Touch > vibrato",0 },
    [P_AT_FILTER]    = { 0, "Touch > filter", 0 },
    [P_AT_WAH]       = { 0, "Touch > wah",    0 },
    /* the arpeggiator (step 8): off to start with */
    [P_ARP]          = { 0, "Arpeggio",       0 },
    [P_ARP_TEMPO]    = { 0, "Tempo",         51 },   /* 120 BPM */
    [P_ARP_DIV]      = { 0, "Note value",    64 },   /* 1/16 */
    [P_ARP_OCT]      = { 0, "Octaves",        0 },
    [P_ARP_GATE]     = { 0, "Note length",   56 },   /* 50 % */
    [P_ARP_LATCH]    = { 0, "Latch",          0 },
    [P_ARP_SYNC]     = { 0, "Sync",         127 },   /* follow MIDI clock when there is one (step 9) */
    /* step 10: how the voices are played: poly, one at a time like a unison stack as before */
    [P_VOICE_MODE]   = { 0, "Voices",         0 },   /* poly */
    [P_UNISON]       = { 0, "Unison",         0 },   /* 1 voice a note */
    [P_UNI_DETUNE]   = { 0, "Unison detune", 40 },   /* ±16 cents */
    [P_LEVEL]        = { 0, "Patch level",  110 },   /* 0 dB: this patch against the others (step 13) */
    /* step 18: LFO 2 and the matrix, doing nothing to start with */
    [P_LFO2_RATE]    = { 0, "LFO 2 rate",    64 },   /* 1.1 Hz */
    [P_LFO2_SHAPE]   = { 0, "LFO 2 shape",    0 },   /* sine */
    [P_LFO2_SYNC]    = { 0, "LFO 2 start",    0 },   /* free-running */
    [P_LFO2_FADE]    = { 0, "LFO 2 fade-in",  0 },
#define MOD_DEFS(n) [P_MOD##n##_SRC] = { 0, "Mod " #n " from", 0 }, [P_MOD##n##_DST] = { 0, "Mod " #n " to", 0 }, \
                    [P_MOD##n##_AMT] = { 0, "Mod " #n " amount", 64 },
    MOD_DEFS(1) MOD_DEFS(2) MOD_DEFS(3) MOD_DEFS(4) MOD_DEFS(5) MOD_DEFS(6)
#undef MOD_DEFS
    /* step 19: all off to start with */
    [P_SYNC]         = { 0, "Osc 2 sync",     0 },
    [P_RING]         = { 0, "Ring mod",       0 },
    [P_DRIVE]        = { 0, "Drive",          0 },
    [P_DRIVE_TYPE]   = { 0, "Drive type",     0 },
};

static volatile int s_last_param = -1;

static inline float x01(int p) { return s_raw[p] / 127.0f; }
static float expo(int p, float lo, float hi) { return lo * powf(hi / lo, x01(p)); }   /* lo..hi, exponentially */

/* what the controls mean */
static float cutoff_hz(void)   { return expo(P_CUTOFF, 40.0f, 16000.0f); }
static float reso(void)        { return x01(P_RESO); }
static float fenv_oct(void)    { return 6.0f * x01(P_FENV); }
static float keytrack(void)    { return x01(P_KEYTRACK); }
static float detune_cents(void){ float x = x01(P_DETUNE); return 50.0f * x * x; }
static float lfo_hz(void)      { return expo(P_LFO_RATE, 0.1f, 20.0f); }
static float lfo_filt_oct(void){ return 3.0f * x01(P_LFO_FILTER); }
static float glide_s(void)     { return s_raw[P_GLIDE] < 2 ? 0.0f : expo(P_GLIDE, 0.005f, 1.0f); }
static float attack_s(int p)   { return expo(p, 0.001f, 5.0f); }
static float decay_s(int p)    { return expo(p, 0.005f, 8.0f); }
/* step 37: the master fader in even decibel steps, -72 dB (1) to 0 dB (127), 0.57 dB a step; 0 is off.
 * (Before, the gain was (v/127)^2: -30 dB came a third of the way up, with little room below.) */
static float volume_gain(void) { return s_volume ? powf(10.0f, ENGINE_MASTER_DB(s_volume) / 20.0f) : 0.0f; }
float engine_master_gain(void) { return volume_gain(); }
static inline float drive_gain(float d) { return 1.0f + 30.6f * d * d; }        /* step 19: +30 dB at full */
static float level_gain(void)  { float x = s_raw[P_LEVEL] / 110.0f; return x * x; }    /* 110 = 0 dB */
static int lfo_shape(void)     { return s_raw[P_LFO_SHAPE] * 5 / 128; }                /* 0..4 */
static int bend_range(void)    { return 1 + s_raw[P_BEND_RANGE] * 11 / 127; }          /* 1..12 semitones */
static float vel_amp(void)     { return x01(P_VEL_AMP); }
static float vel_filt_oct(void){ return 4.0f * x01(P_VEL_FILTER); }
static int osc2_oct(void)      { int r = s_raw[P_OSC2_OCT]; return r < 43 ? -1 : r < 85 ? 0 : 1; }
static float vib_depth(void)   { return 2.0f * x01(P_VIB_DEPTH); }                      /* semitones */
static float chorus_hz(void)   { return expo(P_CHORUS_RATE, 0.1f, 5.0f); }
static float delay_s(void)     { return expo(P_DLY_TIME, 0.02f, FX_DELAY_MAX_S); }
static float delay_fb(void)    { return 0.9f * x01(P_DLY_FB); }
static float rev_time(void)    { return expo(P_REV_TIME, 0.3f, 10.0f); }
static float rev_tone(void)    { return expo(P_REV_TONE, 1200.0f, 12000.0f); }
static float send(int p)       { float x = x01(p); return x * x; }                      /* a fader's taper */
static int wave(int p)         { return s_raw[p] * 3 / 128; }                          /* W_* */
static float pulse_w(void)     { return 0.5f - 0.45f * x01(P_PW); }                    /* 50 % .. 5 % */
static int filter_type(void)   { return s_raw[P_FILTER_TYPE] * 4 / 128; }              /* F_* */
enum { M_POLY, M_MONO, M_LEGATO };
static int voice_mode(void)    { return s_raw[P_VOICE_MODE] * 3 / 128; }               /* M_* */
static const int s_uni_n[6] = { 1, 2, 3, 4, 6, 8 };
static int unison(void)        { return s_uni_n[s_raw[P_UNISON] * 6 / 128]; }
static float uni_cents(void)   { return 50.0f * x01(P_UNI_DETUNE); }                  /* the outer voices: ± this */
static const char *const s_vmodes[3] = { "Poly", "Mono", "Legato" };
static float oct4(int p)       { return 4.0f * x01(p); }                               /* filter: up to 4 octaves */
static float oct3(int p)       { return 3.0f * x01(p); }                               /* wah: LFO > filter, up to 3 */
static const char *const s_shapes[5] = { "Sine", "Triangle", "Saw", "Square", "Random" };
static const char *const s_waves[3] = { "Saw", "Pulse", "Triangle" };
static const char *const s_filters[4] = { "Low-pass 12", "Ladder 24", "High-pass", "Band-pass" };

/* step 18: LFO 2 and the matrix */
static const char *const s_shapes2[7] = { "Sine", "Triangle", "Saw up", "Saw down", "Square", "S & H", "Smooth rnd" };
static float lfo2_hz(void)     { return expo(P_LFO2_RATE, 0.05f, 25.0f); }
static int lfo2_shape(void)    { return s_raw[P_LFO2_SHAPE] * 7 / 128; }
static float lfo2_fade_s(void) { return 6.0f * x01(P_LFO2_FADE) * x01(P_LFO2_FADE); }   /* up to 6 s */
static const char *const s_msrc[MS_COUNT] = { "Off", "LFO 1", "LFO 2", "Filter env", "Amp env", "Velocity",
                                              "Key", "Mod wheel", "Aftertouch", "Random", "Pitch bend", "Fixed",
                                              "Pad X", "Pad Y" };
static const char *const s_msrc_help[MS_COUNT] = {
    "Nothing", "The LFO on Panel and More", "Its own LFO for each note", "The filter envelope, 0 to 1",
    "The amp envelope, 0 to 1", "How hard the key was played", "Up above C4, down below",
    "The mod wheel", "Key or channel pressure", "A new value for each note", "The pitch bend wheel",
    "Always full: a fixed offset", "The XY pad: left -, centre 0, right +",
    "The XY pad: down -, centre 0, up +" };
static const char *const s_mdst[MD_COUNT] = { "Off", "Pitch", "Osc 2 pitch", "Pulse width", "Osc mix", "Cutoff",
                                              "Resonance", "Level", "Noise", "Sub osc", "LFO 2 rate", "Filter env amt",
                                              "Drive", "Ring mod" };
/* what an amount of 100 % does to each destination, from a source at its full value */
static const float s_mdst_scale[MD_COUNT] = { 0, 12.0f, 12.0f, 0.45f, 1.0f, 6.0f, 1.0f, 1.0f, 1.0f, 1.0f, 3.0f, 1.0f,
                                              1.0f, 1.0f };
const char *engine_mod_src_name(int s) { return s >= 0 && s < MS_COUNT ? s_msrc[s] : "?"; }
const char *engine_mod_dst_name(int d) { return d >= 0 && d < MD_COUNT ? s_mdst[d] : "?"; }
const char *engine_mod_src_help(int s) { return s >= 0 && s < MS_COUNT ? s_msrc_help[s] : ""; }
static int mod_src(int i) { int s = s_raw[P_MOD_SRC(i)]; return s < MS_COUNT ? s : 0; }
static int mod_dst(int i) { int d = s_raw[P_MOD_DST(i)]; return d < MD_COUNT ? d : 0; }
static float mod_amt_raw(int p)                         /* -1..1, finer near the middle */
{
    float a = ((float)s_raw[p] - 64.0f) / 63.0f;
    a = a < -1.0f ? -1.0f : a > 1.0f ? 1.0f : a;
    return a * fabsf(a);
}
enum { W_SAW, W_PULSE, W_TRI };
enum { F_LP12, F_LP24, F_HP, F_BP };

/* ------------------------------------------------------------ voices */
typedef struct {
    uint8_t note;
    uint8_t part;               /* A (0) or B (1) (step 17) */
    bool gate;                  /* key is down */
    bool sustained;             /* key is up but the pedal holds it */
    uint32_t age;               /* when it started: lower = older */
    float vel_gain;
    float vel_oct;              /* how much brighter this note's velocity makes it, in octaves */
    float press;                /* its own aftertouch (polyphonic), 0..1 */
    float pitch;                /* semitones (MIDI note numbers), gliding towards note */
    float det;                  /* its unison offset, semitones (step 10) */
    float ph1, ph2;             /* oscillator phase, 0..1 */
    float ic1, ic2, ic3, ic4;   /* filter state (the ladder uses all four) */
    float phs;                  /* the sub-oscillator's phase */
    uint32_t nz;                /* its noise generator */
    env_t amp, filt;
    /* step 18 */
    float velx;                 /* its velocity, 0..1 */
    float rnd;                  /* a random number for this note, -1..1 */
    float lfo2_ph, lfo2_sh, lfo2_prev, lfo2_age;   /* its LFO 2: phase, random levels, seconds since the note began */
    uint32_t lfo2_rand;
    float mgain;                /* the matrix's level, as last block (for a smooth change), < 0: none yet */
    /* step 19: hard sync delays osc 2 by a sample, to smooth the jump where osc 1 restarts it */
    float o2_held;
    float o2_dc;                /* and takes off the steady offset a synced wave has (as AC coupling would) */
} voice_t;

static voice_t s_v[ENGINE_VOICES];
static float s_fs = 48000.0f, s_inv_fs = 1.0f / 48000.0f;

/* worked out from the controls by recalc() */
static volatile engine_live_t s_live;           /* the newest voice, for the screen (step 14) */
static uint32_t s_rand = 22222; /* its generator */
static uint32_t s_rand2 = 44444;    /* the matrix's (step 18): kept apart, so the sound without it is as before */

static float s_bend;            /* -1..1 */
static float s_pad_x, s_pad_y;                          /* the XY pad (step 25), as heard */
static volatile float s_pad_tx, s_pad_ty;               /* ... and where the finger is (the screen's task) */
void engine_set_pad(float x, float y)
{
    s_pad_tx = x < -1.0f ? -1.0f : x > 1.0f ? 1.0f : x;
    s_pad_ty = y < -1.0f ? -1.0f : y > 1.0f ? 1.0f : y;
}
static float s_mod;             /* 0..1 */
static float s_press;           /* channel aftertouch, 0..1 (step 7) */
static uint32_t s_age;
static int s_active, s_part_active[ENGINE_PARTS];
/* step 10: the voice mode, and in mono the keys held, oldest first */
static void all_release(void);

static void recalc(void)
{
    adsr_t amp = { attack_s(P_AMP_A), decay_s(P_AMP_D), x01(P_AMP_S), decay_s(P_AMP_R) };
    adsr_t flt = { attack_s(P_FLT_A), decay_s(P_FLT_D), x01(P_FLT_S), decay_s(P_FLT_R) };
    adsr_coefs(&s_amp_c, &amp, s_fs);
    adsr_coefs(&s_filt_c, &flt, s_fs / ENGINE_BLOCK);        /* the filter env runs once per block */
    s_cutoff = cutoff_hz();
    s_k = 2.0f - 1.94f * reso();                             /* filter damping: 2 = none, 0.06 = near self-oscillation */
    s_fenv = fenv_oct();
    s_keytrack = keytrack();
    float m = x01(P_MIX);
    s_l1 = 0.9f * (1.0f - m);
    s_l2 = 0.9f * m;
    s_detune_ratio = exp2f(detune_cents() / 1200.0f + (float)osc2_oct());
    s_bend_semis = (float)bend_range();
    s_vib_max = vib_depth();
    s_lfo_hz = lfo_hz();
    s_lfo_filt = lfo_filt_oct();
    float g = glide_s();
    s_glide_coef = g > 0 ? 1.0f - expf(-(float)ENGINE_BLOCK / (g * s_fs / 4.6f)) : 1.0f;   /* ~99 % there in g seconds */
    s_master = 0.45f * volume_gain() * level_gain() * P->gain;   /* the clipper starts to bite around 4-5 loud voices */
    s_w1 = wave(P_OSC1_WAVE);
    s_w2 = wave(P_OSC2_WAVE);
    s_pw = pulse_w();
    s_pwm = 0.45f * x01(P_PWM);
    s_sub = 0.9f * x01(P_SUB);
    s_noise = 0.6f * x01(P_NOISE) * x01(P_NOISE);
    int ft = filter_type();
    if (ft != s_ftype) {                                     /* a different filter: start its state afresh */
        for (int i = 0; i < ENGINE_VOICES; i++)
            if (s_v[i].part == PI_) s_v[i].ic1 = s_v[i].ic2 = s_v[i].ic3 = s_v[i].ic4 = 0.0f;
        s_ftype = ft;
    }
    s_kl = 3.9f * reso();
    P->reso = reso();
    P->mixm = m;
    P->lfo2_hz = lfo2_hz();                                  /* step 18 */
    P->lfo2_shape = lfo2_shape();
    P->lfo2_key = s_raw[P_LFO2_SYNC] >= 64;
    {
        float fd = lfo2_fade_s();
        P->lfo2_fade_inv = fd > 0.0f ? 1.0f / fd : 0.0f;
    }
    P->sync = s_raw[P_SYNC] >= 64;                           /* step 19 */
    P->ring = 0.9f * x01(P_RING);
    P->drive = x01(P_DRIVE);
    P->drive_hard = s_raw[P_DRIVE_TYPE] >= 64;
    P->nmod = 0;
    for (int i = 0; i < MOD_SLOTS; i++) {
        int sr = mod_src(i), d = mod_dst(i);
        float a = mod_amt_raw(P_MOD_AMT(i));
        if (!sr || !d || a == 0.0f) continue;
        P->mod_src[P->nmod] = (uint8_t)sr;
        P->mod_dst[P->nmod] = (uint8_t)d;
        P->mod_amt[P->nmod] = a * s_mdst_scale[d];
        P->nmod++;
    }
    {
        int m = voice_mode(), u = unison();
        if (m != s_mode || u != s_uni) {                     /* a different way of playing: start clean */
            all_release();
            s_mode = m;
            s_uni = u;
        }
        s_uni_semis = uni_cents() / 100.0f;
    }
    s_wheel_filt = oct4(P_WHEEL_FILTER);
    s_wheel_wah = oct3(P_WHEEL_WAH);
    s_at_vib = 2.0f * x01(P_AT_VIB);                         /* semitones, like the wheel's vibrato */
    s_at_filt = oct4(P_AT_FILTER);
    s_at_wah = oct3(P_AT_WAH);                                    /* the ladder's feedback: 4 = self-oscillation */
    P->dsend = send(P_DLY_LEVEL);                            /* each part's own sends (step 17) */
    P->rsend = send(P_REV_LEVEL);
    {                                                        /* its own chorus and delay (step 24); */
        fx_params_t fx = { x01(P_CHORUS), chorus_hz(), delay_s(), delay_fb(), send(P_DLY_LEVEL),
                           rev_time(), rev_tone(), send(P_REV_LEVEL) };   /* the reverb's time, tone: A's */
        fx_set((int)(P - s_part), &fx);
    }
}

static bool s_fx_started;
const char *engine_fx_memory(void) { return fx_memory(); }

void engine_init(float fs)
{
    memset(s_v, 0, sizeof(s_v));
    s_bend = s_mod = s_press = 0.0f;
    s_pad_x = s_pad_y = s_pad_tx = s_pad_ty = 0.0f;           /* step 25 */
    s_age = 0;
    s_last_param = -1;
    s_edit = 0;
    s_volume = s_def[P_VOLUME].initial;
    s_fs = fs;
    s_inv_fs = 1.0f / fs;
    if (!s_fx_started) { fx_init(fs); s_fx_started = true; }   /* once: its lines stay allocated */
    for (int q = ENGINE_PARTS - 1; q >= 0; q--) {            /* (A last: its effects stay) */
        P = &s_part[q];
        memset(P, 0, sizeof(*P));
        P->mode = M_POLY;
        P->uni = 1;
        P->last_pitch = -1;
        P->gain = 1.0f;
        P->ftype = 0;
        P->lfo_rand = 22222;
        P->lfo2_rand = 33333;
        P->pan = 0.0f; P->pan_l = P->pan_r = P->pan_l_now = P->pan_r_now = 1.0f;   /* step 22: centred */
        for (int p = 0; p < P_COUNT; p++) s_raw[p] = s_def[p].initial;
        recalc();
        P->dsend_now = P->dsend;
        P->rsend_now = P->rsend;
    }
    /* free-running oscillators: spread the start phases so chords don't all start in step */
    for (int i = 0; i < ENGINE_VOICES; i++) {
        s_v[i].ph1 = (float)((i * 7) % ENGINE_VOICES) / ENGINE_VOICES;
        s_v[i].ph2 = (float)((i * 11) % ENGINE_VOICES) / ENGINE_VOICES;
        s_v[i].nz = 12345u + 7919u * (uint32_t)i;
    }
}

int engine_active_voices(void) { return s_active; }
int engine_part_voices(int part) { return part >= 0 && part < ENGINE_PARTS ? s_part_active[part] : 0; }

/* ------------------------------------------------------------ voice allocation */
/* taken: voices already given to this note (a unison stack), not to be picked again */
static voice_t *pick_voice(uint8_t note, uint32_t taken)
{
    for (int q = 0; q < ENGINE_PARTS; q++)                   /* the other part's mono stack is its own (step 17) */
        if (q != PI_ && s_part[q].mode != M_POLY)
            for (int k = 0; k < s_part[q].uni; k++) taken |= 1u << (q * 8 + k);
#define FREE(i) (!(taken & (1u << (i))))
    for (int i = 0; i < ENGINE_VOICES; i++)                  /* same key again: reuse its voice */
        if (FREE(i) && s_v[i].amp.stage != ENV_IDLE && s_v[i].note == note && s_v[i].part == PI_) return &s_v[i];
    for (int i = 0; i < ENGINE_VOICES; i++)                  /* a silent voice */
        if (FREE(i) && s_v[i].amp.stage == ENV_IDLE) return &s_v[i];

    voice_t *best = NULL;                                    /* the quietest released voice */
    for (int i = 0; i < ENGINE_VOICES; i++) {
        voice_t *v = &s_v[i];
        if (FREE(i) && !v->gate && !v->sustained && (!best || v->amp.level < best->amp.level)) best = v;
    }
    if (best) return best;
    for (int i = 0; i < ENGINE_VOICES; i++)                  /* else the oldest note */
        if (FREE(i) && (!best || s_v[i].age < best->age)) best = &s_v[i];
    return best;
#undef FREE
}

static void release(voice_t *v)
{
    if (v->amp.stage != ENV_IDLE) v->amp.stage = ENV_RELEASE;
    if (v->filt.stage != ENV_IDLE) v->filt.stage = ENV_RELEASE;
}
static void all_release(void)                                /* this part's notes let go, keys and pedal forgotten */
{
    for (int i = 0; i < ENGINE_VOICES; i++) {
        if (s_v[i].part != PI_) continue;
        s_v[i].gate = s_v[i].sustained = false;
        release(&s_v[i]);
    }
    s_nheld = 0;
}

/* start (or take over) voice v for a note; det: its unison offset; retrig: restart the envelopes */
static void start_voice(voice_t *v, uint8_t note, uint8_t vel, float det, float gain, bool retrig)
{
    bool fresh = v->amp.stage == ENV_IDLE;
    if (fresh) {                                             /* fresh voice: clear the filter */
        v->ic1 = v->ic2 = v->ic3 = v->ic4 = 0.0f;
        v->amp.level = v->filt.level = 0.0f;
        if (s_uni > 1) {                                     /* a stack: each voice from its own phase */
            s_rand = s_rand * 1664525u + 1013904223u;
            v->ph1 = (float)(s_rand >> 8) / 16777216.0f;
            s_rand = s_rand * 1664525u + 1013904223u;
            v->ph2 = (float)(s_rand >> 8) / 16777216.0f;
        }
    }
    /* A reused or stolen voice keeps its envelope level and oscillator phase
     * and attacks from there, so taking it over doesn't click. */
    float x = vel / 127.0f;
    v->note = note;
    v->part = (uint8_t)PI_;
    v->det = det;
    float a = vel_amp();                                     /* 0: every note equally loud; 1: the full curve */
    v->vel_gain = ((1.0f - a) + a * (0.25f + 0.75f * x * x)) * gain;
    v->vel_oct = vel_filt_oct() * x;
    v->press = 0.0f;
    v->velx = x;                                             /* step 18: for the matrix */
    s_rand2 = s_rand2 * 1664525u + 1013904223u;
    v->rnd = (float)(s_rand2 >> 8) / 8388608.0f - 1.0f;
    if (fresh) v->mgain = -1.0f;
    if (retrig || fresh || v->amp.stage == ENV_RELEASE) {   /* LFO 2: from the start, or in step with the free one */
        v->lfo2_age = 0.0f;
        if (P->lfo2_key) {
            v->lfo2_ph = 0.0f;
            v->lfo2_rand = s_rand2 ^ 0x5bd1e995u;
            v->lfo2_rand = v->lfo2_rand * 1664525u + 1013904223u;
            v->lfo2_sh = (float)(v->lfo2_rand >> 8) / 8388608.0f - 1.0f;
            v->lfo2_prev = 0.0f;
        } else {
            v->lfo2_ph = P->lfo2_ph; v->lfo2_sh = P->lfo2_sh; v->lfo2_prev = P->lfo2_prev; v->lfo2_rand = P->lfo2_rand;
        }
    }
    /* glide: from the last note played (in mono, from wherever the voice is), sliding to this one */
    if (s_mode == M_POLY || fresh)
        v->pitch = (s_glide_coef < 1.0f && s_last_pitch >= 0) ? s_last_pitch : (float)note;
    if (s_glide_coef >= 1.0f) v->pitch = (float)note;
    v->gate = true;
    v->sustained = false;
    v->age = ++s_age;
    if (retrig || fresh || v->amp.stage == ENV_RELEASE) {
        v->amp.stage = ENV_ATTACK;
        v->filt.stage = ENV_ATTACK;
    }
}

/* the unison stack's k-th offset, spread evenly between ± the detune */
static float uni_det(int k) { return s_uni < 2 ? 0.0f : s_uni_semis * (2.0f * (float)k / (float)(s_uni - 1) - 1.0f); }
static float uni_gain(void) { return s_uni < 2 ? 1.0f : 1.0f / sqrtf((float)s_uni); }

/* mono and legato: the stack always uses the first s_uni voices */
static void mono_play(uint8_t note, uint8_t vel, bool retrig)
{
    for (int k = 0; k < s_uni; k++) start_voice(&s_v[PI_ * 8 + k], note, vel, uni_det(k), uni_gain(), retrig);   /* A: 0-7, B: 8-15 */
    s_last_pitch = note;
}

static void note_on(uint8_t note, uint8_t vel)
{
    if (s_mode != M_POLY) {
        bool held = s_nheld > 0;
        for (int i = 0; i < s_nheld; i++)                    /* the same key again: to the top */
            if (s_held[i] == note) { memmove(&s_held[i], &s_held[i + 1], (size_t)(s_nheld - i - 1)); memmove(&s_held_vel[i], &s_held_vel[i + 1], (size_t)(s_nheld - i - 1)); s_nheld--; break; }
        if (s_nheld == 16) { memmove(s_held, s_held + 1, 15); memmove(s_held_vel, s_held_vel + 1, 15); s_nheld--; }
        s_held[s_nheld] = note;
        s_held_vel[s_nheld++] = vel;
        mono_play(note, vel, s_mode == M_MONO || !held);   /* legato: no new attack while a key is held */
        return;
    }
    uint32_t taken = 0;
    for (int k = 0; k < s_uni; k++) {
        voice_t *v = pick_voice(note, taken);
        taken |= 1u << (v - s_v);
        start_voice(v, note, vel, uni_det(k), uni_gain(), true);
    }
    s_last_pitch = note;
}
static void note_off(uint8_t note)
{
    if (s_mode != M_POLY) {
        int i;
        for (i = 0; i < s_nheld && s_held[i] != note; i++) {}
        if (i == s_nheld) return;                            /* not held (already let go) */
        bool top = i == s_nheld - 1;
        memmove(&s_held[i], &s_held[i + 1], (size_t)(s_nheld - i - 1));
        memmove(&s_held_vel[i], &s_held_vel[i + 1], (size_t)(s_nheld - i - 1));
        s_nheld--;
        if (!top) return;                                    /* an older key: the note sounding stays */
        if (s_nheld) {                                       /* back to the key still held, without a new attack */
            mono_play(s_held[s_nheld - 1], s_held_vel[s_nheld - 1], false);
            return;
        }
    }
    for (int i = 0; i < ENGINE_VOICES; i++) {
        voice_t *v = &s_v[i];
        if (!v->gate || v->note != note || v->part != PI_) continue;
        v->gate = false;
        if (s_pedal) v->sustained = true;
        else release(v);
    }
}

static void pedal(bool down)                                 /* this part's (step 17) */
{
    s_pedal = down;
    if (down) return;
    for (int i = 0; i < ENGINE_VOICES; i++)
        if (s_v[i].sustained && s_v[i].part == PI_) { s_v[i].sustained = false; release(&s_v[i]); }
}

/* ------------------------------------------------------------ MIDI */
/* step 24: the reverb is shared, so its time and tone are Part A's whichever part is being changed */
static int owner(int part, int p) { return (p == P_REV_TIME || p == P_REV_TONE) ? 0 : part; }
bool engine_param_shared(int p) { return owner(1, p) == 0; }

void engine_set_param_part(int part, int p, int v, bool mark)
{
    if (p < 0 || p >= P_COUNT || part < 0 || part >= ENGINE_PARTS) return;
    if (mark) part = owner(part, p);                         /* a touch or a knob (a patch loads as it is) */
    uint8_t x = (uint8_t)(v < 0 ? 0 : v > 127 ? 127 : v);
    if (mark) s_last_param = p;
    if (p == P_VOLUME) {                                     /* the master: both parts */
        s_volume = x;
        for (int q = ENGINE_PARTS - 1; q >= 0; q--) { P = &s_part[q]; s_raw[P_VOLUME] = x; recalc(); }
        return;
    }
    P = &s_part[part];
    s_raw[p] = x;
    recalc();
}
void engine_set_param(int p, int v, bool mark) { engine_set_param_part(s_edit, p, v, mark); }
/* step 22: where a part sits, left to right. The centre is unity on both sides; off centre, the
 * power stays the same (so hard left is +3 dB on the left, nothing on the right). Only the dry sound
 * moves: the delay and reverb stay spread across both sides. */
void engine_set_part_pan(int part, float pan)
{
    if (part < 0 || part >= ENGINE_PARTS) return;
    pan = pan < -1.0f ? -1.0f : pan > 1.0f ? 1.0f : pan;
    part_t *pp = &s_part[part];
    pp->pan = pan;
    if (pan == 0.0f) { pp->pan_l = pp->pan_r = 1.0f; return; }
    float th = (pan + 1.0f) * 0.25f * 3.14159265f;           /* 0 .. pi/2 */
    pp->pan_l = 1.41421356f * cosf(th);
    pp->pan_r = 1.41421356f * sinf(th);
}

void engine_set_part_gain(int part, float g)
{
    if (part < 0 || part >= ENGINE_PARTS) return;
    P = &s_part[part];
    P->gain = g;
    recalc();
}
void engine_set_edit_part(int part) { if (part >= 0 && part < ENGINE_PARTS) s_edit = part; }
int engine_edit_part(void) { return s_edit; }

static void control(uint8_t cc, uint8_t v)
{
    if (cc == 7) cc = s_def[P_VOLUME].cc;                    /* the usual volume controller too */
    for (int p = 0; p < P_COUNT; p++)
        if (s_def[p].cc && s_def[p].cc == cc) { engine_set_param_part(PI_, p, v, true); return; }
    switch (cc) {
    case 1:   s_mod = v / 127.0f; break;
    case 64:  pedal(v >= 64); break;
    case 120:                                                /* all sound off: silence now */
        for (int q = 0; q < ENGINE_PARTS; q++) s_part[q].nheld = 0;
        for (int i = 0; i < ENGINE_VOICES; i++) {
            s_v[i].gate = s_v[i].sustained = false;
            s_v[i].amp.stage = s_v[i].filt.stage = ENV_IDLE;
            s_v[i].amp.level = s_v[i].filt.level = 0.0f;
        }
        break;
    case 123: {                                              /* all notes off: release, both parts */
        s_press = 0.0f;
        part_t *keep = P;
        for (int q = 0; q < ENGINE_PARTS; q++) { P = &s_part[q]; s_pedal = false; all_release(); }
        P = keep;
        break;
    }
    }
}

void engine_midi(uint8_t status, uint8_t d1, uint8_t d2) { engine_midi_part(0, status, d1, d2); }

void engine_midi_part(int part, uint8_t status, uint8_t d1, uint8_t d2)
{
    P = &s_part[part < 0 || part >= ENGINE_PARTS ? 0 : part];
    d1 &= 0x7F;
    d2 &= 0x7F;
    switch (status & 0xF0) {
    case 0x90: if (d2) note_on(d1, d2); else note_off(d1); break;
    case 0x80: note_off(d1); break;
    case 0xB0: control(d1, d2); break;
    case 0xE0: s_bend = ((float)(((int)d2 << 7) | d1) - 8192.0f) / 8192.0f; break;
    case 0xD0: s_press = d1 / 127.0f; break;                 /* channel aftertouch: every note */
    case 0xA0:                                               /* polyphonic aftertouch: that key's note */
        for (int i = 0; i < ENGINE_VOICES; i++)
            if (s_v[i].note == d1 && s_v[i].gate) s_v[i].press = d2 / 127.0f;
        break;
    }
}

/* ------------------------------------------------------------ the parameters, for the screen */
int engine_param_value_part(int part, int p)
{
    if (p == P_VOLUME) return s_volume;
    return (p >= 0 && p < P_COUNT && part >= 0 && part < ENGINE_PARTS) ? s_part[part].raw[p] : 0;
}
int engine_param_value(int p) { return engine_param_value_part(owner(s_edit, p), p); }
uint8_t engine_param_cc(int p) { return (p >= 0 && p < P_COUNT) ? s_def[p].cc : 0; }
uint8_t engine_param_initial(int p) { return (p >= 0 && p < P_COUNT) ? s_def[p].initial : 0; }
const char *engine_param_name(int p) { return (p >= 0 && p < P_COUNT) ? s_def[p].name : ""; }
int engine_last_param(void) { return s_last_param; }

static void fmt_time(float s, char *b, size_t n)
{
    if (s < 0.9995f) snprintf(b, n, "%d ms", (int)(s * 1000.0f + 0.5f));
    else snprintf(b, n, "%.*f s", s < 9.95f ? 2 : 1, (double)s);
}

static void param_text(int p, char *b, size_t n);
void engine_param_text(int p, char *b, size_t n)
{
    P = &s_part[owner(s_edit, p)];                           /* the part being edited (this task's P) */
    param_text(p, b, n);
    P = &s_part[s_edit];
}
/* what a setting would read at another value (step 21: the screen's tumblers list the choices) */
void engine_param_text_for(int p, int raw, char *b, size_t n)
{
    static part_t scratch;                                   /* (only the screen's task calls this) */
    scratch = s_part[owner(s_edit, p)];
    scratch.raw[p] = (uint8_t)(raw < 0 ? 0 : raw > 127 ? 127 : raw);
    P = &scratch;
    param_text(p, b, n);
    P = &s_part[s_edit];
}
static void param_text(int p, char *b, size_t n)
{
    switch (p) {
    case P_CUTOFF: {
        float f = cutoff_hz();
        if (f < 999.5f) snprintf(b, n, "%d Hz", (int)(f + 0.5f));
        else snprintf(b, n, "%.1f kHz", (double)(f / 1000.0f));
        break;
    }
    case P_RESO: case P_KEYTRACK: case P_AMP_S: case P_FLT_S:
        snprintf(b, n, "%d %%", (int)(x01(p) * 100.0f + 0.5f));
        break;
    case P_FENV:       snprintf(b, n, "+%.1f oct", (double)fenv_oct()); break;
    case P_MIX: {
        int sq = (int)(x01(P_MIX) * 100.0f + 0.5f);
        snprintf(b, n, sq == 0 ? "Osc 1" : sq == 100 ? "Osc 2" : "%d / %d", 100 - sq, sq);
        break;
    }
    case P_OSC1_WAVE: case P_OSC2_WAVE: snprintf(b, n, "%s", s_waves[wave(p)]); break;
    case P_PW:         snprintf(b, n, "%d %%", (int)(pulse_w() * 100.0f + 0.5f)); break;
    case P_WHEEL_FILTER: case P_AT_FILTER: case P_WHEEL_WAH: case P_AT_WAH:
        if (s_raw[p]) snprintf(b, n, "+%.1f oct", (double)(p == P_WHEEL_FILTER || p == P_AT_FILTER ? oct4(p) : oct3(p)));
        else snprintf(b, n, "Off");
        break;
    case P_ARP:        snprintf(b, n, "%s", arp_mode_name(s_raw[p])); break;
    case P_ARP_TEMPO:  snprintf(b, n, "%d BPM", arp_bpm_of(s_raw[p])); break;
    case P_ARP_DIV:    snprintf(b, n, "%s", arp_div_name(s_raw[p])); break;
    case P_ARP_OCT:    snprintf(b, n, "%d octave%s", arp_octaves_of(s_raw[p]), arp_octaves_of(s_raw[p]) > 1 ? "s" : ""); break;
    case P_ARP_GATE:   snprintf(b, n, "%d %%", arp_gate_of(s_raw[p])); break;
    case P_ARP_LATCH:  snprintf(b, n, "%s", s_raw[p] >= 64 ? "On" : "Off"); break;
    case P_VOICE_MODE: snprintf(b, n, "%s", s_vmodes[voice_mode()]); break;
    case P_UNISON: {
        int u = unison();
        if (u == 1) snprintf(b, n, "Off");
        else snprintf(b, n, "%d voices", u);
        break;
    }
    case P_UNI_DETUNE: snprintf(b, n, "%d cents", (int)(uni_cents() + 0.5f)); break;
    case P_ARP_SYNC:   snprintf(b, n, "%s", s_raw[p] >= 64 ? "Clock (auto)" : "Own tempo"); break;
    case P_AT_VIB:
        if (s_raw[p]) snprintf(b, n, "%.2f semis", (double)(2.0f * x01(p))); else snprintf(b, n, "Off");
        break;
    case P_PWM: case P_SUB: case P_NOISE:
        if (s_raw[p]) snprintf(b, n, "%d %%", (int)(x01(p) * 100.0f + 0.5f)); else snprintf(b, n, "Off");
        break;
    case P_FILTER_TYPE: snprintf(b, n, "%s", s_filters[filter_type()]); break;
    case P_DETUNE:     snprintf(b, n, "%.1f cents", (double)detune_cents()); break;
    case P_LFO_RATE:   snprintf(b, n, "%.*f Hz", lfo_hz() < 9.95f ? 1 : 0, (double)lfo_hz()); break;
    case P_LFO_FILTER: if (s_raw[p]) snprintf(b, n, "%.1f oct", (double)lfo_filt_oct()); else snprintf(b, n, "Off"); break;
    case P_GLIDE:      if (glide_s() > 0) fmt_time(glide_s(), b, n); else snprintf(b, n, "Off"); break;
    case P_AMP_A: case P_FLT_A: fmt_time(attack_s(p), b, n); break;
    case P_AMP_D: case P_AMP_R: case P_FLT_D: case P_FLT_R: fmt_time(decay_s(p), b, n); break;
    case P_LFO_SHAPE:  snprintf(b, n, "%s", s_shapes[lfo_shape()]); break;
    case P_BEND_RANGE: snprintf(b, n, "%d semitone%s", bend_range(), bend_range() == 1 ? "" : "s"); break;
    case P_VEL_AMP:    snprintf(b, n, "%d %%", (int)(vel_amp() * 100.0f + 0.5f)); break;
    case P_VEL_FILTER: if (s_raw[p]) snprintf(b, n, "+%.1f oct", (double)vel_filt_oct()); else snprintf(b, n, "Off"); break;
    case P_OSC2_OCT:   snprintf(b, n, "%s", osc2_oct() < 0 ? "Octave down" : osc2_oct() > 0 ? "Octave up" : "Same"); break;
    case P_VIB_DEPTH:  snprintf(b, n, "%.2f semis", (double)vib_depth()); break;
    case P_CHORUS: case P_DLY_LEVEL: case P_REV_LEVEL:
        if (s_raw[p]) snprintf(b, n, "%d %%", (int)(x01(p) * 100.0f + 0.5f)); else snprintf(b, n, "Off");
        break;
    case P_CHORUS_RATE: snprintf(b, n, "%.2f Hz", (double)chorus_hz()); break;
    case P_DLY_TIME:   fmt_time(delay_s(), b, n); break;
    case P_DLY_FB:     snprintf(b, n, "%d %%", (int)(delay_fb() * 100.0f + 0.5f)); break;
    case P_REV_TIME:   fmt_time(rev_time(), b, n); break;
    case P_REV_TONE: {
        float f = rev_tone();
        if (f < 999.5f) snprintf(b, n, "%d Hz", (int)(f + 0.5f));
        else snprintf(b, n, "%.1f kHz", (double)(f / 1000.0f));
        break;
    }
    case P_LFO2_RATE:  snprintf(b, n, "%.*f Hz", lfo2_hz() < 9.95f ? (lfo2_hz() < 0.995f ? 2 : 1) : 0, (double)lfo2_hz()); break;
    case P_LFO2_SHAPE: snprintf(b, n, "%s", s_shapes2[lfo2_shape()]); break;
    case P_LFO2_SYNC:  snprintf(b, n, "%s", s_raw[p] >= 64 ? "Each note" : "Free"); break;
    case P_LFO2_FADE:  if (s_raw[p]) fmt_time(lfo2_fade_s(), b, n); else snprintf(b, n, "Off"); break;
    case P_MOD1_SRC: case P_MOD2_SRC: case P_MOD3_SRC: case P_MOD4_SRC: case P_MOD5_SRC: case P_MOD6_SRC:
        snprintf(b, n, "%s", s_msrc[mod_src((p - P_MOD1_SRC) / 3)]); break;
    case P_MOD1_DST: case P_MOD2_DST: case P_MOD3_DST: case P_MOD4_DST: case P_MOD5_DST: case P_MOD6_DST:
        snprintf(b, n, "%s", s_mdst[mod_dst((p - P_MOD1_DST) / 3)]); break;
    case P_MOD1_AMT: case P_MOD2_AMT: case P_MOD3_AMT: case P_MOD4_AMT: case P_MOD5_AMT: case P_MOD6_AMT: {
        int d = mod_dst((p - P_MOD1_AMT) / 3);
        float a = mod_amt_raw(p);
        if (a == 0.0f) snprintf(b, n, "0");
        else if (d == MD_PITCH || d == MD_OSC2) snprintf(b, n, "%+.*f semis", fabsf(a * 12.0f) < 0.995f ? 2 : 1, (double)(a * 12.0f));
        else if (d == MD_CUTOFF || d == MD_LFO2_RATE) snprintf(b, n, "%+.*f oct", fabsf(a * s_mdst_scale[d]) < 0.995f ? 2 : 1, (double)(a * s_mdst_scale[d]));
        else snprintf(b, n, "%+.*f %%", fabsf(a) < 0.0995f ? 1 : 0, (double)(a * 100.0f));
        break;
    }
    case P_SYNC:       snprintf(b, n, "%s", s_raw[p] >= 64 ? "On" : "Off"); break;
    case P_RING:       if (s_raw[p]) snprintf(b, n, "%d %%", s_raw[p] * 100 / 127); else snprintf(b, n, "Off"); break;
    case P_DRIVE:      if (s_raw[p]) snprintf(b, n, "+%.0f dB", (double)(20.0f * log10f(drive_gain(x01(P_DRIVE))))); else snprintf(b, n, "Off"); break;
    case P_DRIVE_TYPE: snprintf(b, n, "%s", s_raw[p] >= 64 ? "Hard" : "Warm"); break;
    case P_LEVEL: {
        float g = level_gain();
        if (g <= 0.0f) snprintf(b, n, "Off");
        else snprintf(b, n, "%+.1f dB", (double)(20.0f * log10f(g)));
        break;
    }
    case P_VOLUME: {
        float g = volume_gain();
        if (g <= 0.0f) snprintf(b, n, "Off");
        else snprintf(b, n, "%.0f dB", (double)(20.0f * log10f(g)));
        break;
    }
    default: if (n) b[0] = 0;
    }
}

/* ------------------------------------------------------------ rendering */
/* PolyBLEP: smooths the step in a saw/square at the moment it happens. */
static inline float polyblep(float t, float dt)
{
    if (t < dt) { t /= dt; return t + t - t * t - 1.0f; }
    if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
    return 0.0f;
}

/* one oscillator sample at phase t (0..1), dt per sample; pw: the pulse's high part */
static inline float osc(int w, float t, float dt, float pw)
{
    switch (w) {
    case W_PULSE: {
        float t2 = t + 1.0f - pw;
        if (t2 >= 1.0f) t2 -= 1.0f;
        return (t < pw ? 1.0f : -1.0f) + polyblep(t, dt) - polyblep(t2, dt) - (2.0f * pw - 1.0f);   /* no DC */
    }
    case W_TRI:
        return t < 0.5f ? 4.0f * t - 1.0f : 3.0f - 4.0f * t;  /* gentle enough not to need smoothing */
    default:
        return 2.0f * t - 1.0f - polyblep(t, dt);
    }
}

/* a cheap, gentle saturation for the ladder's input: a cubic (no division), flat beyond ±1.5 */
static inline float sat(float x)
{
    if (x > 1.5f) x = 1.5f;
    if (x < -1.5f) x = -1.5f;
    return x - 0.148148f * x * x * x;
}

static inline float soft_clip(float x)
{
    if (x > 3.0f) x = 3.0f;
    if (x < -3.0f) x = -3.0f;
    float y = x * (27.0f + x * x) / (27.0f + 9.0f * x * x);   /* tanh-like, reaches +/-1 at +/-3 */
    return y > 1.0f ? 1.0f : y < -1.0f ? -1.0f : y;          /* never a hair over, whatever the rounding */
}

/* Drive (step 19). Warm: before the filter, rounded like an overdriven filter input. Hard: after
 * the filter, a cubic clip with a sharper knee, for a fuzzier edge. The gain goes up to +30 dB and
 * the level is brought back down as it rises, so turning it up mostly changes the tone, not the
 * loudness. */
/* the level brought back down: the loudness that drive adds levels off at about +5 dB (warm) or
 * +2.5 dB (hard), measured on the factory sounds */
static inline float drive_comp(float g, bool hard) { return expf(-(hard ? 0.288f : 0.61f) * (1.0f - expf(-(g - 1.0f) / 1.3f))); }
static inline float hard_clip(float x)
{
    if (x > 1.0f) return 0.6667f;
    if (x < -1.0f) return -0.6667f;
    return x - x * x * x * 0.3333f;
}

/* LFO 2 (step 18): its value, -1..1, and moving it on */
static inline float lfo2_value(int shape, float ph, float sh, float prev)
{
    switch (shape) {
    case 1:  return ph < 0.5f ? 4.0f * ph - 1.0f : 3.0f - 4.0f * ph;      /* triangle */
    case 2:  return 2.0f * ph - 1.0f;                                     /* saw up */
    case 3:  return 1.0f - 2.0f * ph;                                     /* saw down */
    case 4:  return ph < 0.5f ? 1.0f : -1.0f;                             /* square */
    case 5:  return sh;                                                   /* sample & hold */
    case 6: { float t = ph * ph * (3.0f - 2.0f * ph); return prev + (sh - prev) * t; }   /* smooth random */
    default: return sinf(TWO_PI_F * ph);
    }
}
static inline void lfo2_step(float *ph, float *sh, float *prev, uint32_t *rnd, float dph)
{
    *ph += dph;
    if (*ph >= 1.0f) {
        *ph -= (float)(int)*ph;
        *prev = *sh;
        *rnd = *rnd * 1664525u + 1013904223u;
        *sh = (float)(*rnd >> 8) / 8388608.0f - 1.0f;
    }
}

void engine_render(float *L, float *R, float *dry)
{
    float outp[ENGINE_PARTS][ENGINE_BLOCK];
    memset(outp, 0, sizeof(outp));
    {                                                        /* the XY pad glides to the finger: ~15 ms (step 25) */
        const float g = 1.0f - expf(-(float)ENGINE_BLOCK * s_inv_fs / 0.015f);
        s_pad_x += (s_pad_tx - s_pad_x) * g;
        s_pad_y += (s_pad_ty - s_pad_y) * g;
        if (fabsf(s_pad_x) < 1e-6f && s_pad_tx == 0.0f) s_pad_x = 0.0f;
        if (fabsf(s_pad_y) < 1e-6f && s_pad_ty == 0.0f) s_pad_y = 0.0f;
    }

    /* control-rate values, for each part (step 17: they were shared by every voice) */
    float lfo_a[ENGINE_PARTS], pitch_mod_a[ENGINE_PARTS], lfo_oct_a[ENGINE_PARTS], pw_a[ENGINE_PARTS];
    bool touch_a[ENGINE_PARTS];
    for (int q = 0; q < ENGINE_PARTS; q++) {
        P = &s_part[q];
        s_lfo_ph += s_lfo_hz * ENGINE_BLOCK * s_inv_fs;
        if (s_lfo_ph >= 1.0f) {
            s_lfo_ph -= 1.0f;
            P->lfo_rand = P->lfo_rand * 1664525u + 1013904223u;   /* the random shape: a new level each cycle */
            s_sh = (float)(P->lfo_rand >> 8) / 8388608.0f - 1.0f;
        }
        float lfo;
        switch (lfo_shape()) {                               /* all -1..1 */
        case 1:  lfo = s_lfo_ph < 0.5f ? 4.0f * s_lfo_ph - 1.0f : 3.0f - 4.0f * s_lfo_ph; break;   /* triangle */
        case 2:  lfo = 1.0f - 2.0f * s_lfo_ph; break;                                            /* saw down */
        case 3:  lfo = s_lfo_ph < 0.5f ? 1.0f : -1.0f; break;                                    /* square */
        case 4:  lfo = s_sh; break;                                                              /* random */
        default: lfo = sinf(TWO_PI_F * s_lfo_ph); break;
        }
        lfo_a[q] = lfo;
        lfo2_step(&P->lfo2_ph, &P->lfo2_sh, &P->lfo2_prev, &P->lfo2_rand, P->lfo2_hz * ENGINE_BLOCK * s_inv_fs);   /* the free one */
        const float vib = lfo * s_mod * s_vib_max;            /* the mod wheel brings in the vibrato */
        pitch_mod_a[q] = s_bend * s_bend_semis + vib;        /* semitones */
        /* the filter: the LFO, plus what the wheel adds (step 7) */
        lfo_oct_a[q] = lfo * (s_lfo_filt + s_mod * s_wheel_wah) + s_mod * s_wheel_filt;
        touch_a[q] = s_at_vib > 0.0f || s_at_filt > 0.0f || s_at_wah > 0.0f;
        float pw = s_pw - s_pwm * (0.5f + 0.5f * lfo);       /* the LFO narrows the pulse (PWM) */
        pw_a[q] = pw < 0.03f ? 0.03f : pw;
    }
    const float fc_max = 0.45f * s_fs;
    const int edit = s_edit;
    int active = 0, per[ENGINE_PARTS] = { 0 };
    voice_t *newest = NULL;                                  /* for the screen's graphs (step 14): the edited part's */
    for (int i = 0; i < ENGINE_VOICES; i++)
        if (s_v[i].amp.stage != ENV_IDLE && s_v[i].part == edit && (!newest || s_v[i].age > newest->age)) newest = &s_v[i];

    for (int i = 0; i < ENGINE_VOICES; i++) {
        voice_t *v = &s_v[i];
        if (v->amp.stage == ENV_IDLE) continue;
        active++;
        const int vp = v->part;
        per[vp]++;
        P = &s_part[vp];
        const float lfo = lfo_a[vp], pitch_mod = pitch_mod_a[vp], lfo_oct = lfo_oct_a[vp], pw = pw_a[vp];
        const bool touch = touch_a[vp];
        float k = s_k;
        float *out = outp[vp];

        v->pitch += ((float)v->note - v->pitch) * s_glide_coef;
        const float fe = env_tick(&v->filt, &s_filt_c);

        /* the modulation matrix (step 18): each route adds its source times its amount to its destination */
        float md[MD_COUNT] = { 0 };
        const int nmod = P->nmod;
        if (nmod) {
            float l2 = lfo2_value(P->lfo2_shape, v->lfo2_ph, v->lfo2_sh, v->lfo2_prev);
            if (P->lfo2_fade_inv > 0.0f) {
                float f = v->lfo2_age * P->lfo2_fade_inv;
                if (f < 1.0f) l2 *= f;
            }
            const float pr = v->press > s_press ? v->press : s_press;
            const float src[MS_COUNT] = { 0.0f, lfo, l2, fe, v->amp.level, v->velx, (v->pitch - 60.0f) / 36.0f,
                                          s_mod, pr, v->rnd, s_bend, 1.0f, s_pad_x, s_pad_y };
            for (int m = 0; m < nmod; m++) md[P->mod_dst[m]] += src[P->mod_src[m]] * P->mod_amt[m];
            const float dt_s = ENGINE_BLOCK * s_inv_fs;
            float hz = P->lfo2_hz;
            if (md[MD_LFO2_RATE] != 0.0f) hz *= exp2f(md[MD_LFO2_RATE]);
            lfo2_step(&v->lfo2_ph, &v->lfo2_sh, &v->lfo2_prev, &v->lfo2_rand, hz * dt_s);
            v->lfo2_age += dt_s;
            if (md[MD_RESO] != 0.0f) {
                float r = P->reso + md[MD_RESO];
                r = r < 0.0f ? 0.0f : r > 1.0f ? 1.0f : r;
                k = 2.0f - 1.94f * r;
            }
        }
        float at_semis = 0.0f, at_oct = 0.0f;                /* aftertouch: the key's own, or the channel's */
        if (touch) {
            const float p = v->press > s_press ? v->press : s_press;
            at_semis = lfo * p * s_at_vib;
            at_oct = p * (s_at_filt + lfo * s_at_wah);
        }
        const float f1 = 440.0f * exp2f((v->pitch + v->det - 69.0f + pitch_mod + at_semis + md[MD_PITCH]) / 12.0f);
        float dt1 = f1 * s_inv_fs;
        if (dt1 > 0.45f) dt1 = 0.45f;
        float dt2 = dt1 * s_detune_ratio;
        if (md[MD_OSC2] != 0.0f) dt2 *= exp2f(md[MD_OSC2] / 12.0f);
        if (dt2 > 0.45f) dt2 = 0.45f;                       /* osc 2 an octave up, on the top notes */

        float fc = s_cutoff * exp2f(s_fenv * (1.0f + md[MD_FENV]) * fe + s_keytrack * (v->pitch - 60.0f) / 12.0f + lfo_oct + at_oct
                                    + v->vel_oct + md[MD_CUTOFF]);
        if (fc > fc_max) fc = fc_max;
        if (fc < 20.0f) fc = 20.0f;
        if (v == newest) s_live.fc = fc;
        const float g = tanf(PI_F * fc * s_inv_fs);
        const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
        const float G = g / (1.0f + g), G2 = G * G, G3 = G2 * G, G4 = G3 * G, H = 1.0f - G;   /* the ladder */
        const float kl = md[MD_RESO] != 0.0f ? 3.9f / 1.94f * (2.0f - k) : s_kl;
        const float lnorm = 1.0f / (1.0f + kl * G4), lgain = 1.0f + 0.5f * kl;

        float ph1 = v->ph1, ph2 = v->ph2, phs = v->phs, ic1 = v->ic1, ic2 = v->ic2, ic3 = v->ic3, ic4 = v->ic4;
        uint32_t nz = v->nz;
        float l1 = s_l1, l2 = s_l2, lsub = s_sub, lnz = s_noise, pwv = pw;
        const float vg = v->vel_gain;
        float gm = 1.0f, gm_step = 0.0f;                     /* the matrix's level, moving smoothly across the block */
        if (nmod) {
            if (md[MD_MIX] != 0.0f) {
                float m = P->mixm + md[MD_MIX];
                m = m < 0.0f ? 0.0f : m > 1.0f ? 1.0f : m;
                l1 = 0.9f * (1.0f - m); l2 = 0.9f * m;
            }
            if (md[MD_PW] != 0.0f) { pwv += md[MD_PW]; pwv = pwv < 0.03f ? 0.03f : pwv > 0.97f ? 0.97f : pwv; }
            if (md[MD_SUB] != 0.0f) { lsub += 0.9f * md[MD_SUB]; lsub = lsub < 0.0f ? 0.0f : lsub > 0.9f ? 0.9f : lsub; }
            if (md[MD_NOISE] != 0.0f) { lnz += 0.6f * md[MD_NOISE]; lnz = lnz < 0.0f ? 0.0f : lnz > 0.6f ? 0.6f : lnz; }
            float tg = 1.0f + md[MD_LEVEL];
            tg = tg < 0.0f ? 0.0f : tg > 2.0f ? 2.0f : tg;
            gm = v->mgain < 0.0f ? tg : v->mgain;
            gm_step = (tg - gm) * (1.0f / ENGINE_BLOCK);
            v->mgain = tg;
        }
        const float dts = 0.5f * dt1;
        const int w1 = s_w1, w2 = s_w2, ft = s_ftype;
        /* step 19: sync, ring, drive (with the matrix's share) */
        const bool sync = P->sync;
        float lring = P->ring, drv = P->drive;
        if (nmod) {
            if (md[MD_RING] != 0.0f) { lring += 0.9f * md[MD_RING]; lring = lring < 0.0f ? 0.0f : lring > 0.9f ? 0.9f : lring; }
            if (md[MD_DRIVE] != 0.0f) { drv += md[MD_DRIVE]; drv = drv < 0.0f ? 0.0f : drv > 1.0f ? 1.0f : drv; }
        }
        const float dg = drv > 0.0f ? drive_gain(drv) : 1.0f, dcomp = drv > 0.0f ? drive_comp(dg, P->drive_hard) : 1.0f;
        const bool warm = drv > 0.0f && !P->drive_hard, hard = drv > 0.0f && P->drive_hard;
        float o2h = v->o2_held, o2dc = v->o2_dc;

        for (int n = 0; n < ENGINE_BLOCK; n++) {
            float o1 = osc(w1, ph1, dt1, pwv), o2 = osc(w2, ph2, dt2, pwv);
            if (!sync) {
                ph1 += dt1; if (ph1 >= 1.0f) ph1 -= 1.0f;
                ph2 += dt2; if (ph2 >= 1.0f) ph2 -= 1.0f;
            } else {
                /* Hard sync (step 19): when osc 1 starts a cycle, osc 2 starts again too. The jump
                 * that makes is smoothed with a polyBLEP spread over this sample and the one before,
                 * so osc 2 comes out a sample late. */
                float o2now = o2, prev_corr = 0.0f;
                ph1 += dt1;
                ph2 += dt2;
                if (ph1 >= 1.0f) {
                    ph1 -= 1.0f;
                    float d = ph1 / dt1;                     /* how far into this sample the restart was, 0..1 */
                    float p = ph2 - dt2 * d;                 /* where osc 2 had got to then */
                    if (p >= 1.0f) p -= 1.0f;
                    float before = osc(w2, p, dt2, pwv), after;
                    ph2 = dt2 * d;
                    /* osc() already smooths a fall from +1 to -1 (saw) or a rise from -1 to +1 (pulse)
                     * at the start of a cycle: count only what it doesn't */
                    float assumed = w2 == W_SAW ? -2.0f : w2 == W_PULSE ? 2.0f : 0.0f;
                    after = w2 == W_SAW ? -1.0f : w2 == W_PULSE ? 1.0f - (2.0f * pwv - 1.0f) : -1.0f;
                    float h = after - before;                /* the jump */
                    float hb = 0.5f * h, ha = 0.5f * (h - assumed);
                    o2now = osc(w2, ph2, dt2, pwv) + ha * (2.0f * d - d * d - 1.0f);
                    prev_corr = hb * d * d;
                } else {
                    if (ph2 >= 1.0f) ph2 -= 1.0f;
                    o2now = osc(w2, ph2, dt2, pwv);
                }
                o2 = o2h + prev_corr;                        /* last sample's, finished off */
                o2h = o2now;
                o2dc += 0.0013f * (o2 - o2dc);               /* about 10 Hz */
                o2 -= o2dc;
            }
            float x = l1 * o1 + l2 * o2;
            if (lring > 0.0f) x += lring * o1 * o2;          /* ring modulation (step 19) */
            if (lsub > 0.0f) {                               /* a square an octave below osc 1 */
                x += lsub * osc(W_PULSE, phs, dts, 0.5f);
                phs += dts; if (phs >= 1.0f) phs -= 1.0f;
            }
            if (lnz > 0.0f) {
                nz = nz * 1664525u + 1013904223u;
                x += lnz * (float)(int32_t)nz * (1.0f / 2147483648.0f);
            }

            if (warm) x = soft_clip(dg * x) * dcomp;           /* drive: Warm, before the filter (step 19) */
            float y;
            if (ft == F_LP24) {
                /* Zavalishin's TPT ladder: four one-pole stages, the feedback solved for this sample,
                 * gently saturated going in */
                float S = G3 * H * ic1 + G2 * H * ic2 + G * H * ic3 + H * ic4;
                float u = sat((lgain * x - kl * S) * lnorm);
                float t, w;
                t = (u - ic1) * G;  w = t + ic1; ic1 = w + t;
                t = (w - ic2) * G;  w = t + ic2; ic2 = w + t;
                t = (w - ic3) * G;  w = t + ic3; ic3 = w + t;
                t = (w - ic4) * G;  y = t + ic4; ic4 = y + t;
            } else {
                /* TPT state-variable filter (Zavalishin / Simper) */
                float v3 = x - ic2;
                float v1 = a1 * ic1 + a2 * v3;
                float v2 = ic2 + a2 * ic1 + a3 * v3;
                ic1 = 2.0f * v1 - ic1;
                ic2 = 2.0f * v2 - ic2;
                y = ft == F_HP ? x - k * v1 - v2 : ft == F_BP ? 1.5f * v1 : v2;
            }
            if (hard) y = hard_clip(dg * y) * dcomp;           /* drive: Hard, after it */
            out[n] += y * env_tick(&v->amp, &s_amp_c) * vg * gm;
            gm += gm_step;
        }
        v->ph1 = ph1; v->ph2 = ph2; v->phs = phs; v->nz = nz; v->o2_held = o2h; v->o2_dc = o2dc;
        if (v == newest) {
            s_live.amp = v->amp.level; s_live.amp_stage = v->amp.stage;
            s_live.flt = v->filt.level; s_live.flt_stage = v->filt.stage;
        }
        v->ic1 = ic1; v->ic2 = ic2; v->ic3 = ic3; v->ic4 = ic4;
        if (v->amp.stage == ENV_IDLE) v->filt.stage = ENV_IDLE;
    }
    s_active = active;
    for (int q = 0; q < ENGINE_PARTS; q++) s_part_active[q] = per[q];

    if (!newest) { s_live.fc = 0.0f; s_live.amp = s_live.flt = 0.0f; s_live.amp_stage = s_live.flt_stage = ENV_IDLE; }
    s_live.voices = active;
    /* each part at its own level, and at its own sends to its delay and the reverb (the sends move
     * to new settings across the block); each goes through its own chorus and delay (step 24) */
    /* (static: the audio task's stack is small, and only it renders) */
    static float px[ENGINE_PARTS][ENGINE_BLOCK], pds[ENGINE_PARTS][ENGINE_BLOCK], prs[ENGINE_PARTS][ENGINE_BLOCK];
    static float pl[ENGINE_PARTS][ENGINE_BLOCK], pr[ENGINE_PARTS][ENGINE_BLOCK];
    fx_in_t fin[ENGINE_PARTS];
    const float inv = 1.0f / ENGINE_BLOCK;
    for (int q = 0; q < ENGINE_PARTS; q++) {
        part_t *pp = &s_part[q];
        const float master = pp->master;
        const float ds0 = pp->dsend_now, ds_step = (pp->dsend - ds0) * inv;
        const float rs0 = pp->rsend_now, rs_step = (pp->rsend - rs0) * inv;
        pp->dsend_now = pp->dsend; pp->rsend_now = pp->rsend;
        const float *o = outp[q];
        for (int n = 0; n < ENGINE_BLOCK; n++) {
            float x = o[n] * master;
            px[q][n] = x;
            pds[q][n] = x * (ds0 + ds_step * (float)n);
            prs[q][n] = x * (rs0 + rs_step * (float)n);
        }
        fin[q] = (fx_in_t){ px[q], NULL, NULL, pds[q], prs[q] };
        /* step 22: off centre, or on its way back */
        if (pp->pan_l != 1.0f || pp->pan_r != 1.0f || pp->pan_l_now != 1.0f || pp->pan_r_now != 1.0f) {
            const float l0 = pp->pan_l_now, l_step = (pp->pan_l - l0) * inv, r0 = pp->pan_r_now, r_step = (pp->pan_r - r0) * inv;
            pp->pan_l_now = pp->pan_l; pp->pan_r_now = pp->pan_r;
            for (int n = 0; n < ENGINE_BLOCK; n++) {
                pl[q][n] = px[q][n] * (l0 + l_step * (float)n);
                pr[q][n] = px[q][n] * (r0 + r_step * (float)n);
            }
            fin[q].in_l = pl[q];
            fin[q].in_r = pr[q];
        }
    }
    if (dry) for (int n = 0; n < ENGINE_BLOCK; n++) { float m = 0.0f; for (int q = 0; q < ENGINE_PARTS; q++) m += px[q][n]; dry[n] = m; }
    fx_process(fin, ENGINE_PARTS, L, R, ENGINE_BLOCK);       /* chorus, delay (each part's), reverb (shared) */
    for (int n = 0; n < ENGINE_BLOCK; n++) { L[n] = soft_clip(L[n]); R[n] = soft_clip(R[n]); }
}

/* ------------------------------------------------------------ for the screen's graphs (step 14) */
void engine_live(engine_live_t *o)
{
    o->fc = s_live.fc; o->amp = s_live.amp; o->flt = s_live.flt;
    o->amp_stage = s_live.amp_stage; o->flt_stage = s_live.flt_stage; o->voices = s_live.voices;
}

float engine_base_cutoff(void) { P = &s_part[s_edit]; return s_cutoff; }

/* The filter's gain at hz for a cutoff fc, in dB: the analogue shapes the filters are modelled on
 * (the TPT filters match them closely below a quarter of the sample rate). */
float engine_filter_db(float hz, float fc)
{
    P = &s_part[s_edit];
    float w = hz / fc, mag;
    if (s_ftype == F_LP24) {
        /* four one-poles 1/(1+jw), the feedback around them, the gain makeup: lgain G^4 / (1 + kl G^4) */
        float re = 1.0f, im = 0.0f;                          /* G^4, G = 1/(1+jw) */
        float d = 1.0f + w * w, gr = 1.0f / d, gi = -w / d;
        for (int i = 0; i < 4; i++) { float r = re * gr - im * gi; im = re * gi + im * gr; re = r; }
        float dr = 1.0f + s_kl * re, di = s_kl * im;
        mag = (1.0f + 0.5f * s_kl) * sqrtf((re * re + im * im) / (dr * dr + di * di));
    } else {
        float a = 1.0f - w * w, b = s_k * w, den = sqrtf(a * a + b * b);
        if (den < 1e-9f) den = 1e-9f;
        mag = s_ftype == F_HP ? w * w / den : s_ftype == F_BP ? 1.5f * w / den : 1.0f / den;
    }
    return 20.0f * log10f(mag > 1e-9f ? mag : 1e-9f);
}
