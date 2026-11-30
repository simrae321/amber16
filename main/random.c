/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/* Random sounds: see random.h. */
#include "random.h"
#include <string.h>

/* ------------------------------------------------------------ a small random number generator */
static uint32_t s_r = 1;
static void seed(uint32_t s) { s_r = s * 2654435761u + 0x9E3779B9u; if (!s_r) s_r = 1; for (int i = 0; i < 4; i++) (void)(s_r ^= s_r << 13, s_r ^= s_r >> 17, s_r ^= s_r << 5); }
static uint32_t next(void) { s_r ^= s_r << 13; s_r ^= s_r >> 17; s_r ^= s_r << 5; return s_r; }
static int rnd(int lo, int hi) { return hi <= lo ? lo : lo + (int)(next() % (uint32_t)(hi - lo + 1)); }   /* lo..hi */
static bool chance(int percent) { return (int)(next() % 100u) < percent; }
static int pick(const uint8_t *a, int n) { return a[next() % (uint32_t)n]; }
#define PICK(...) pick((const uint8_t[]){ __VA_ARGS__ }, (int)sizeof((const uint8_t[]){ __VA_ARGS__ }))
static int clamp(int v) { return v < 0 ? 0 : v > 127 ? 127 : v; }

static const char *const s_names[RND_FAMILIES] = { "Any", "Bass", "Lead", "Pad", "Pluck", "Keys", "FX" };
const char *rnd_family_name(int f) { return f >= 0 && f < RND_FAMILIES ? s_names[f] : "?"; }

/* the choices, as the engine reads them */
enum { SAW = 0, PULSE = 64, TRI = 127 };
enum { LP12 = 0, LADDER = 48, HP = 80, BP = 112 };
enum { POLY = 0, MONO = 64, LEGATO = 127 };
enum { OCT_DOWN = 0, OCT_SAME = 64, OCT_UP = 127 };

static bool is_fx(int p) { return p >= P_FX_FIRST && p < P_FX_FIRST + P_FX_COUNT; }

/* a route into the first free slot of the matrix */
static void route(uint8_t *v, int src, int dst, int amt)
{
    for (int i = 0; i < MOD_SLOTS; i++) {
        if (v[P_MOD_SRC(i)] != MS_OFF) continue;
        v[P_MOD_SRC(i)] = (uint8_t)src;
        v[P_MOD_DST(i)] = (uint8_t)dst;
        v[P_MOD_AMT(i)] = (uint8_t)clamp(amt);
        return;
    }
}

int rnd_new(int family, const uint8_t cur[P_COUNT], bool keep_fx, uint32_t sd, uint8_t v[P_COUNT])
{
    seed(sd);
    if (family <= RND_ANY || family >= RND_FAMILIES) family = rnd(RND_BASS, RND_FX);
    for (int p = 0; p < P_COUNT; p++) v[p] = engine_param_initial(p);   /* everything plain to start */
    v[P_VOLUME] = cur[P_VOLUME];
    for (int i = 0; i < MOD_SLOTS; i++) { v[P_MOD_SRC(i)] = MS_OFF; v[P_MOD_DST(i)] = MD_OFF; v[P_MOD_AMT(i)] = 64; }

    /* the oscillators: two waves, a mix, some detune; the second sometimes an octave away */
    v[P_OSC1_WAVE] = (uint8_t)PICK(SAW, SAW, PULSE, TRI);
    v[P_OSC2_WAVE] = (uint8_t)PICK(SAW, PULSE, PULSE, TRI);
    v[P_MIX] = (uint8_t)rnd(20, 108);
    v[P_DETUNE] = (uint8_t)rnd(15, 70);
    v[P_OSC2_OCT] = (uint8_t)(chance(70) ? OCT_SAME : PICK(OCT_DOWN, OCT_UP));
    v[P_PW] = (uint8_t)rnd(0, 70);
    v[P_KEYTRACK] = (uint8_t)rnd(40, 90);
    v[P_FILTER_TYPE] = (uint8_t)PICK(LP12, LP12, LADDER, LADDER);
    v[P_VEL_FILTER] = (uint8_t)(chance(50) ? rnd(30, 90) : 0);
    v[P_VEL_AMP] = (uint8_t)rnd(70, 127);
    v[P_LFO_RATE] = (uint8_t)rnd(60, 105);
    v[P_LFO_SHAPE] = (uint8_t)(chance(70) ? 0 : rnd(0, 127));
    v[P_CHORUS_RATE] = (uint8_t)rnd(35, 70);
    v[P_DLY_TIME] = (uint8_t)rnd(70, 110);
    v[P_DLY_FB] = (uint8_t)rnd(25, 65);
    v[P_REV_TIME] = (uint8_t)rnd(45, 85);
    v[P_REV_TONE] = (uint8_t)rnd(55, 90);
    v[P_LFO2_RATE] = (uint8_t)rnd(50, 95);
    int level = 110;

    switch (family) {
    case RND_BASS:
        v[P_CUTOFF] = (uint8_t)rnd(22, 58); v[P_RESO] = (uint8_t)rnd(20, 80); v[P_FENV] = (uint8_t)rnd(55, 100);
        v[P_OSC2_OCT] = (uint8_t)(chance(50) ? OCT_DOWN : OCT_SAME);
        v[P_OSC1_WAVE] = (uint8_t)PICK(SAW, PULSE); v[P_OSC2_WAVE] = (uint8_t)PICK(SAW, PULSE);
        v[P_SUB] = (uint8_t)(chance(60) ? rnd(30, 90) : 0);
        v[P_AMP_A] = (uint8_t)rnd(0, 6); v[P_AMP_D] = (uint8_t)rnd(45, 90); v[P_AMP_S] = (uint8_t)rnd(50, 110); v[P_AMP_R] = (uint8_t)rnd(5, 35);
        v[P_FLT_A] = (uint8_t)rnd(0, 10); v[P_FLT_D] = (uint8_t)rnd(30, 80); v[P_FLT_S] = (uint8_t)rnd(0, 50); v[P_FLT_R] = (uint8_t)rnd(10, 40);
        if (chance(55)) { v[P_VOICE_MODE] = (uint8_t)PICK(MONO, LEGATO); v[P_GLIDE] = (uint8_t)(chance(50) ? rnd(10, 40) : 0); }
        if (chance(35)) { v[P_DRIVE] = (uint8_t)rnd(30, 85); v[P_DRIVE_TYPE] = (uint8_t)PICK(0, 0, 127); }
        v[P_CHORUS] = (uint8_t)(chance(25) ? rnd(10, 40) : 0);
        v[P_REV_LEVEL] = (uint8_t)(chance(30) ? rnd(10, 30) : 0);
        if (chance(40)) route(v, MS_VEL, MD_CUTOFF, rnd(85, 100));
        level = 114;
        break;
    case RND_LEAD:
        v[P_CUTOFF] = (uint8_t)rnd(55, 95); v[P_RESO] = (uint8_t)rnd(10, 70); v[P_FENV] = (uint8_t)rnd(30, 80);
        v[P_OSC2_OCT] = (uint8_t)PICK(OCT_SAME, OCT_SAME, OCT_UP);
        v[P_AMP_A] = (uint8_t)rnd(0, 25); v[P_AMP_D] = (uint8_t)rnd(50, 100); v[P_AMP_S] = (uint8_t)rnd(80, 120); v[P_AMP_R] = (uint8_t)rnd(25, 65);
        v[P_FLT_A] = (uint8_t)rnd(0, 40); v[P_FLT_D] = (uint8_t)rnd(40, 90); v[P_FLT_S] = (uint8_t)rnd(20, 80); v[P_FLT_R] = (uint8_t)rnd(30, 70);
        if (chance(70)) { v[P_VOICE_MODE] = (uint8_t)PICK(MONO, LEGATO, LEGATO); v[P_GLIDE] = (uint8_t)(chance(60) ? rnd(15, 55) : 0); }
        if (chance(25)) { v[P_SYNC] = 127; v[P_OSC2_WAVE] = SAW; route(v, MS_FENV, MD_OSC2, rnd(105, 127)); route(v, MS_FIXED, MD_OSC2, rnd(90, 108)); }
        if (chance(30)) { v[P_DRIVE] = (uint8_t)rnd(20, 70); v[P_DRIVE_TYPE] = (uint8_t)PICK(0, 127); }
        if (chance(50)) {                                       /* vibrato that grows as the note is held */
            v[P_LFO2_RATE] = (uint8_t)rnd(88, 100); v[P_LFO2_SYNC] = 127; v[P_LFO2_FADE] = (uint8_t)rnd(40, 70);
            route(v, MS_LFO2, MD_PITCH, rnd(70, 76));
        }
        v[P_DLY_LEVEL] = (uint8_t)(chance(60) ? rnd(20, 60) : 0);
        v[P_REV_LEVEL] = (uint8_t)rnd(15, 55);
        v[P_CHORUS] = (uint8_t)(chance(30) ? rnd(15, 50) : 0);
        break;
    case RND_PAD:
        v[P_CUTOFF] = (uint8_t)rnd(45, 85); v[P_RESO] = (uint8_t)rnd(0, 50); v[P_FENV] = (uint8_t)rnd(10, 55);
        v[P_DETUNE] = (uint8_t)rnd(40, 110);
        v[P_AMP_A] = (uint8_t)rnd(55, 100); v[P_AMP_D] = (uint8_t)rnd(60, 110); v[P_AMP_S] = (uint8_t)rnd(85, 120); v[P_AMP_R] = (uint8_t)rnd(65, 110);
        v[P_FLT_A] = (uint8_t)rnd(40, 95); v[P_FLT_D] = (uint8_t)rnd(60, 110); v[P_FLT_S] = (uint8_t)rnd(30, 100); v[P_FLT_R] = (uint8_t)rnd(60, 110);
        v[P_CHORUS] = (uint8_t)rnd(40, 100);
        if (v[P_OSC1_WAVE] == PULSE || v[P_OSC2_WAVE] == PULSE) v[P_PWM] = (uint8_t)rnd(20, 70);
        if (chance(30)) { v[P_UNISON] = (uint8_t)PICK(22, 43); v[P_UNI_DETUNE] = (uint8_t)rnd(25, 60); level -= 4; }
        v[P_LFO_FILTER] = (uint8_t)(chance(40) ? rnd(5, 30) : 0);
        v[P_LFO_RATE] = (uint8_t)rnd(30, 70);
        v[P_REV_LEVEL] = (uint8_t)rnd(50, 100); v[P_REV_TIME] = (uint8_t)rnd(70, 100);
        v[P_DLY_LEVEL] = (uint8_t)(chance(40) ? rnd(15, 50) : 0);
        if (chance(40)) route(v, MS_LFO2, MD_PW, rnd(95, 110));
        level = 105;
        break;
    case RND_PLUCK:
        v[P_CUTOFF] = (uint8_t)rnd(30, 70); v[P_RESO] = (uint8_t)rnd(20, 70); v[P_FENV] = (uint8_t)rnd(65, 110);
        v[P_AMP_A] = 0; v[P_AMP_D] = (uint8_t)rnd(30, 75); v[P_AMP_S] = (uint8_t)rnd(0, 15); v[P_AMP_R] = (uint8_t)rnd(25, 60);
        v[P_FLT_A] = 0; v[P_FLT_D] = (uint8_t)rnd(20, 70); v[P_FLT_S] = (uint8_t)rnd(0, 30); v[P_FLT_R] = (uint8_t)rnd(20, 60);
        v[P_DLY_LEVEL] = (uint8_t)(chance(70) ? rnd(25, 70) : 0);
        v[P_REV_LEVEL] = (uint8_t)rnd(20, 60);
        v[P_CHORUS] = (uint8_t)(chance(40) ? rnd(20, 60) : 0);
        route(v, MS_VEL, MD_CUTOFF, rnd(88, 104));
        level = 114;
        break;
    case RND_KEYS:
        v[P_OSC1_WAVE] = (uint8_t)PICK(TRI, PULSE, SAW); v[P_OSC2_WAVE] = (uint8_t)PICK(TRI, PULSE);
        v[P_CUTOFF] = (uint8_t)rnd(45, 80); v[P_RESO] = (uint8_t)rnd(0, 40); v[P_FENV] = (uint8_t)rnd(25, 65);
        v[P_AMP_A] = (uint8_t)rnd(0, 6); v[P_AMP_D] = (uint8_t)rnd(65, 100); v[P_AMP_S] = (uint8_t)rnd(15, 75); v[P_AMP_R] = (uint8_t)rnd(30, 60);
        v[P_FLT_A] = (uint8_t)rnd(0, 6); v[P_FLT_D] = (uint8_t)rnd(45, 90); v[P_FLT_S] = (uint8_t)rnd(10, 60); v[P_FLT_R] = (uint8_t)rnd(30, 60);
        v[P_VEL_FILTER] = (uint8_t)rnd(40, 90); v[P_VEL_AMP] = (uint8_t)rnd(85, 120);
        v[P_CHORUS] = (uint8_t)rnd(20, 70);
        v[P_REV_LEVEL] = (uint8_t)rnd(25, 60);
        v[P_DLY_LEVEL] = (uint8_t)(chance(25) ? rnd(15, 40) : 0);
        if (chance(40)) v[P_LFO_FILTER] = (uint8_t)rnd(5, 20);
        break;
    default: /* RND_FX: the odd ones; still within reach of music */
        v[P_CUTOFF] = (uint8_t)rnd(30, 100); v[P_RESO] = (uint8_t)rnd(30, 95); v[P_FENV] = (uint8_t)rnd(20, 120);
        v[P_FILTER_TYPE] = (uint8_t)PICK(LP12, LADDER, HP, BP);
        v[P_AMP_A] = (uint8_t)rnd(0, 90); v[P_AMP_D] = (uint8_t)rnd(40, 115); v[P_AMP_S] = (uint8_t)rnd(30, 120); v[P_AMP_R] = (uint8_t)rnd(40, 110);
        v[P_FLT_A] = (uint8_t)rnd(0, 100); v[P_FLT_D] = (uint8_t)rnd(30, 115); v[P_FLT_S] = (uint8_t)rnd(0, 100); v[P_FLT_R] = (uint8_t)rnd(30, 110);
        v[P_NOISE] = (uint8_t)(chance(50) ? rnd(10, 80) : 0);
        v[P_LFO_FILTER] = (uint8_t)(chance(60) ? rnd(20, 90) : 0);
        v[P_LFO_SHAPE] = (uint8_t)rnd(0, 127);
        if (chance(50)) v[P_RING] = (uint8_t)rnd(40, 127);
        if (chance(40)) { v[P_SYNC] = 127; route(v, MS_LFO2, MD_OSC2, rnd(95, 120)); route(v, MS_FIXED, MD_OSC2, rnd(90, 110)); }
        if (chance(40)) { v[P_DRIVE] = (uint8_t)rnd(30, 90); v[P_DRIVE_TYPE] = (uint8_t)PICK(0, 127); }
        v[P_LFO2_SHAPE] = (uint8_t)rnd(0, 127);
        v[P_LFO2_RATE] = (uint8_t)rnd(40, 110);
        if (chance(60)) route(v, MS_LFO2, PICK(MD_PITCH, MD_CUTOFF, MD_PW, MD_MIX, MD_NOISE), PICK(30, 98, 104, 110));
        if (chance(40)) route(v, MS_RANDOM, PICK(MD_PITCH, MD_CUTOFF), rnd(80, 100));
        v[P_DLY_LEVEL] = (uint8_t)rnd(20, 80); v[P_DLY_FB] = (uint8_t)rnd(40, 85);
        v[P_REV_LEVEL] = (uint8_t)rnd(30, 100); v[P_REV_TIME] = (uint8_t)rnd(60, 110);
        v[P_CHORUS] = (uint8_t)(chance(40) ? rnd(20, 90) : 0);
        level = 104;
        break;
    }

    /* the XY pad (step 25), often: across, the filter; up and down, something to suit */
    if (chance(60)) {
        route(v, MS_PAD_X, MD_CUTOFF, rnd(100, 110));
        route(v, MS_PAD_Y, family == RND_PAD ? MD_PW : family == RND_FX ? MD_RING : MD_RESO, rnd(96, 108));
    }
    /* keep it well behaved: no runaway resonance, nothing too loud */
    if (v[P_FILTER_TYPE] == LADDER && v[P_RESO] > 95) v[P_RESO] = 95;
    if (v[P_DRIVE] > 60) level -= 6;
    if (v[P_RESO] > 80) level -= 4;
    v[P_LEVEL] = (uint8_t)clamp(level);
    if (keep_fx) for (int p = P_FX_FIRST; p < P_FX_FIRST + P_FX_COUNT; p++) v[p] = cur[p];
    return family;
}

/* ------------------------------------------------------------ mutate */
static bool leave_alone(int p)
{
    if (p == P_VOLUME || p == P_LEVEL || p == P_VOICE_MODE || p == P_UNISON || p == P_BEND_RANGE) return true;
    if (p >= P_ARP && p <= P_ARP_SYNC) return true;              /* the arpeggiator: as it is */
    for (int i = 0; i < MOD_SLOTS; i++) if (p == P_MOD_SRC(i) || p == P_MOD_DST(i)) return true;   /* the wiring */
    return false;
}
static bool choice_like(int p)
{
    return p == P_OSC1_WAVE || p == P_OSC2_WAVE || p == P_FILTER_TYPE || p == P_OSC2_OCT || p == P_LFO_SHAPE
        || p == P_LFO2_SHAPE || p == P_LFO2_SYNC || p == P_SYNC || p == P_DRIVE_TYPE;
}

void rnd_mutate(uint8_t v[P_COUNT], int strength, bool keep_fx, uint32_t sd)
{
    seed(sd);
    const bool shake = strength >= 2;
    const int prob = shake ? 45 : 25, spread = shake ? 22 : 9;
    int changed = 0;
    for (int tries = 0; tries < 3 && !changed; tries++) {
        for (int p = 0; p < P_COUNT; p++) {
            if (leave_alone(p) || (keep_fx && is_fx(p))) continue;
            if (choice_like(p)) {
                if (shake && chance(8)) {
                    if (p == P_OSC1_WAVE || p == P_OSC2_WAVE) v[p] = (uint8_t)PICK(SAW, PULSE, TRI);
                    else if (p == P_FILTER_TYPE) v[p] = (uint8_t)PICK(LP12, LADDER, LADDER, HP, BP);
                    else if (p == P_OSC2_OCT) v[p] = (uint8_t)PICK(OCT_DOWN, OCT_SAME, OCT_SAME, OCT_UP);
                    else if (p == P_SYNC || p == P_LFO2_SYNC || p == P_DRIVE_TYPE) v[p] = v[p] >= 64 ? 0 : 127;
                    else v[p] = (uint8_t)rnd(0, 127);
                    changed++;
                }
                continue;
            }
            bool amt = false;
            for (int i = 0; i < MOD_SLOTS; i++) if (p == P_MOD_AMT(i)) amt = v[P_MOD_SRC(i)] != MS_OFF;
            bool silent_off = v[p] == 0 && !amt;                /* off stays off, mostly: no noise from nowhere */
            if (silent_off && !(shake && chance(6))) continue;
            if (!chance(prob)) continue;
            int d = (rnd(-spread, spread) + rnd(-spread, spread)) / 2;   /* mostly small, sometimes more */
            if (!d) d = chance(50) ? 1 : -1;
            int nv = clamp(v[p] + d);
            if (amt && (v[p] - 64) * (nv - 64) < 0) nv = 64 + (v[p] > 64 ? 1 : -1);   /* a route keeps its direction */
            v[p] = (uint8_t)nv;
            changed++;
        }
    }
    if (v[P_FILTER_TYPE] * 4 / 128 == 1 && v[P_RESO] > 95) v[P_RESO] = 95;    /* the ladder: not quite screaming */
}
