/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/* Patches: see patch.h. */
#include "patch.h"
#include "chord.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "synth.h"
#include "engine.h"
#include "steps.h"
#include "drums.h"
#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
static const char *TAG = "patch";
#else
#define ESP_LOGI(t, ...) ((void)0)
#define ESP_LOGW(t, ...) ((void)0)
#endif

typedef struct {
    bool used;
    char name[PATCH_NAME + 1];
    uint8_t v[P_COUNT];
} patch_t;

/* ------------------------------------------------------------ the factory sounds, slots 1-8
 * In the engine's order: cutoff, resonance, filter env, key track, saw/square, detune, LFO rate,
 * LFO > filter, glide | amp A D S R | filter A D S R | volume | LFO shape, bend range, vel > loudness,
 * vel > filter, osc 2 octave (0 down, 64 same, 127 up), vibrato depth |
 * chorus, chorus rate, delay time, delay repeats, delay level, reverb time, reverb tone, reverb level |
 * osc 1 wave, osc 2 wave (0 saw, 64 pulse, 127 triangle), pulse width, LFO > width, sub, noise,
 * filter type (0 low-pass 12, 48 ladder 24, 80 high-pass, 112 band-pass) |
 * wheel > filter, wheel > wah, touch > vibrato, touch > filter, touch > wah |
 * arpeggio (0 off, 22 up, 43 down, 64 up & down, 86 random, 107 as played), tempo (51 = 120 BPM),
 * note value (0 1/4, 22 1/8, 43 1/8 T, 64 1/16, 86 1/16 T, 107 1/32), octaves (0, 32, 64, 96 = 1-4),
 * note length, latch (0 off, 127 on) | sync (0 own tempo, 127 MIDI clock when there is one) |
 * voices (0 poly, 64 mono, 127 legato), unison (0 off, 22 2, 43 3, 64 4, 86 6, 107 8 voices), unison detune |
 * patch level (step 13: the patch's loudness, 110 = 0 dB; the "volume" column is now ignored, the
 * master volume being the fader's, for every patch) */
static const struct { int slot; const char *name; uint8_t v[P_COUNT]; } s_factory[] = {
    { 0, "Warm Saw", { 66, 44, 64, 64, 56,  47, 96,  0,  0,  24, 70,  89,  70,  24,  75, 25,  70, 110,   0, 12, 127,  0,  64, 32,  50, 52, 90, 40,  0, 60, 70, 40,   0, 64,  0,  0,  0,  0,  0,   0,  0,  0,  0,  0,   0, 51, 64,  0, 56,  0, 127,   0,  0, 40, 110 } },
    { 1, "Fat Bass", { 40, 60, 80, 40, 20,  70, 96,  0, 30,   0, 70, 100,  30,   0,  60, 10,  40, 115,   0, 12, 127, 40,   0, 32,   0, 52, 90, 40,  0, 40, 60,  0,   0, 64,  0,  0,  0,  0,  0,   0,  0,  0,  0,  0,   0, 51, 64,  0, 56,  0, 127,   0,  0, 40, 115 } },
    { 2, "Soft Pad", { 60, 30, 40, 50, 64, 100, 50, 30,  0,  90, 90, 110, 100,  95, 100, 70, 100, 105,  32, 12,  60,  0,  64, 32,  85, 40,100, 55, 55, 95, 60, 85,   0, 64,  0,  0,  0,  0,  0,   0,  0,  0,  0,  0,   0, 51, 64,  0, 56,  0, 127,   0,  0, 40, 105 } },
    { 3, "Brass",    { 50, 25, 85, 60, 30,  60, 96,  0,  0,  40, 80, 100,  50,  55,  75, 50,  50, 110,   0, 12,  90, 70,  64, 32,  40, 60, 90, 40,  0, 65, 70, 45,   0, 64,  0,  0,  0,  0,  0,   0,  0,  0,  0,  0,   0, 51, 64,  0, 56,  0, 127,   0,  0, 40, 110 } },
    { 4, "Pluck",    { 45, 50, 95, 80, 50,  40, 96,  0,  0,   0, 75,   0,  60,   0,  55,  0,  50, 115,   0, 12, 127, 60,  64, 32,  30, 52, 85, 60, 70, 65, 75, 45,   0, 64,  0,  0,  0,  0,  0,   0,  0,  0,  0,  0,   0, 51, 64,  0, 56,  0, 127,   0,  0, 40, 115 } },
    { 5, "Lead",     { 75, 55, 50, 70, 80,  30, 96,  0, 45,  10, 70, 110,  45,  10,  70, 60,  45, 110,   0, 12, 100, 30, 127, 40,  20, 52, 95, 45, 60, 55, 70, 35,   0, 64,  0,  0,  0,  0,  0,   0,  0,  0,  0,  0,   0, 51, 64,  0, 56,  0, 127,   0,  0, 40, 110 } },
    { 6, "Strings",  { 68, 15, 20, 60, 10, 110, 90,  0,  0,  75, 80, 115,  85,  70,  80, 90,  85, 105,   0, 12,  70, 20,  64, 25,  100,62, 90, 40,  0,100, 55, 85,   0, 64,  0,  0,  0,  0,  0,   0,  0,  0,  0,  0,   0, 51, 64,  0, 56,  0, 127,   0,  0, 40, 105 } },
    { 7, "Wobble",   { 45, 95, 20, 40, 20,  50, 75, 85,  0,   5, 80, 115,  40,  10,  70, 80,  40, 110,   0, 12, 100,  0,   0, 32,   0, 52, 90, 40,  0, 45, 60, 25,   0, 64,  0,  0,  0,  0,  0,   0,  0,  0,  0,  0,   0, 51, 64,  0, 56,  0, 127,   0,  0, 40, 110 } },
    /* step 6: the new oscillators and filters, in slots 10-13 (a slot you've saved to keeps yours) */
    { 9, "Ladder Bass",  { 35, 75, 85, 40, 30,  20, 96,  0,  0,   0, 70, 100,  30,   0,  55, 15,  40, 112,   0, 12, 110, 40,   0, 32,   0, 52, 90, 40,  0, 40, 60,  0,    0, 64, 30,  0, 80,  0, 48,   0,  0,  0,  0,  0,   0, 51, 64,  0, 56,  0, 127,   0,  0, 40, 112 } },
    {10, "PWM Strings",  { 70, 15, 20, 60, 64,  60, 50,  0,  0,  80, 85, 115,  85,  70,  80, 90,  85, 105,  26, 12,  60, 10,  64, 25,  90, 45, 90, 40,  0, 95, 60, 70,   64, 64, 40, 80,  0,  0,  0,   0,  0,  0,  0,  0,   0, 51, 64,  0, 56,  0, 127,   0,  0, 40, 105 } },
    {11, "Breathy Flute",{ 62, 20, 25, 80,  0,  10, 90,  0, 20,  50, 70, 105,  60,  40,  75, 60,  60, 110,   0, 12,  90, 30,  64, 30,   0, 52, 85, 40, 30, 70, 65, 50,  127, 64,  0,  0,  0, 45,  0,   0,  0,  0,  0,  0,   0, 51, 64,  0, 56,  0, 127,   0,  0, 40, 110 } },
    {12, "Hollow Sweep", { 60, 85, 30, 60, 40,  50, 26, 70,  0,  40, 80, 110,  80,  20,  80, 70,  80, 110,   0, 12,  80,  0,  64, 32,  60, 52,100, 55, 35, 85, 55, 60,    0, 64,  0,  0,  0, 10,112,   0,  0,  0,  0,  0,   0, 51, 64,  0, 56,  0, 127,   0,  0, 40, 110 } },
    {13, "Arp Pluck",    { 55, 60, 90, 80, 50,  30, 96,  0,  0,   0, 70,   0,  50,   0,  50,  0,  50, 112,   0, 12, 110, 50,  64, 32,  30, 52, 86, 50, 45, 60, 75, 40,    0, 64,  0,  0,  0,  0,  0,   0,  0,  0,  0,  0,  22, 51, 64, 32, 50,  0, 127,   0,  0, 40, 112 } },
    /* step 8b: more sounds, in slots 15-24 */
    {14, "Juno Pad",     { 64, 25, 25, 50, 50,  30, 45,  0,  0,  85, 85, 110,  90,  70,  85, 90,  90, 105,  26, 12,  60, 15,  64, 25, 110, 40, 90, 40,  0, 85, 60, 55,   64,  0, 30, 50,  0,  0,  0,   0,  0,  0,  0,  0,   0, 51, 64,  0, 56,  0, 127,   0,  0, 40, 105 } },
    {15, "Moog Lead",    { 72, 60, 70, 70, 50,  25, 96,  0, 50,   5, 70, 110,  45,   0,  70, 50,  50, 122,   0, 12,  90, 40,  64, 40,   0, 52, 95, 45, 35, 55, 70, 30,    0,  0,  0,  0, 40,  0, 48,  30,  0,  0,  0,  0,   0, 51, 64,  0, 56,  0, 127,   0,  0, 40, 122 } },
    {16, "Acid Bass",    { 30,105,100, 50,  0,   0, 96,  0, 20,   0, 60,  90,  25,   0,  50,  0,  30, 110,   0, 12,  80, 70,  64, 32,   0, 52, 85, 45, 25, 40, 60, 10,    0, 64,  0,  0,  0,  0, 48,  60,  0,  0, 40,  0,   0, 51, 64,  0, 56,  0, 127,   0,  0, 40, 110 } },
    {17, "Rave Stab",    { 80, 30, 60, 60, 64, 100, 96,  0,  0,   0, 65,  40,  40,   0,  60, 30,  50, 105,   0, 12, 100, 30, 127, 32,  70, 60, 90, 40, 30, 55, 75, 40,    0,  0,  0,  0,  0,  0,  0,   0,  0,  0,  0,  0,   0, 51, 64,  0, 56,  0, 127,   0,  0, 40, 105 } },
    {18, "Glass Bells",  {100, 20, 20, 90, 40,  15, 96,  0,  0,   0,100,   0, 100,   0,  90, 30,  90, 110,   0, 12, 110, 20, 127, 25,  30, 52,100, 40, 20, 95, 90, 70,  127, 64,100,  0,  0,  0,  0,   0,  0,  0,  0,  0,   0, 51, 64,  0, 56,  0, 127,   0,  0, 40, 110 } },
    {19, "Combo Organ",  { 90,  0,  0, 60, 50,   0, 96,  0,  0,   0,  0, 127,  20,   0,   0,127,  20,  80,   0, 12,  40,  0, 127, 40,  40, 90, 90, 40,  0, 55, 80, 30,   64, 64,  0,  0, 60,  0,  0,   0,  0,  0,  0,  0,   0, 51, 64,  0, 56,  0, 127,   0,  0, 40,  80 } },
    {20, "Slow Sweep",   { 35, 60, 85, 50, 55,  70, 30, 20,  0,  95, 90, 115, 100, 105, 100, 80, 100, 105,   0, 12,  50,  0,  64, 25,  80, 35,100, 50, 30,105, 55, 80,    0,  0,  0,  0,  0,  0, 48,   0,  0,  0,  0,  0,   0, 51, 64,  0, 56,  0, 127,   0,  0, 40, 105 } },
    {21, "Arp Dreams",   { 70, 40, 70, 70, 50,  30, 50,  0,  0,   0, 75,   0,  60,   0,  60,  0,  60, 108,  26, 12, 100, 40,  64, 25,  60, 40, 92, 55, 50, 80, 70, 55,   64, 64, 40, 60,  0,  0,  0,   0,  0,  0,  0,  0,  86, 40, 86, 64, 40,  0, 127,   0,  0, 40, 108 } },
    {22, "Funky Clav",   { 55, 50,  0, 40,  0,   0, 96,  0,  0,   0, 55,   0,  30,   0,  45, 20,  30, 125,   0, 12, 110, 60,  64, 32,  20, 80, 90, 40,  0, 40, 80, 15,   64, 64,105,  0,  0,  0, 80,   0, 80,  0,  0,  0,   0, 51, 64,  0, 56,  0, 127,   0,  0, 40, 125 } },
    {23, "Deep Sub",     { 45, 10, 20, 40,  0,   0, 96,  0, 10,   0, 70, 115,  30,   0,  60, 60,  40,  88,   0, 12,  90, 10,  64, 32,   0, 52, 90, 40,  0, 40, 60,  0,  127, 64,  0,  0, 90,  0,  0,   0,  0,  0,  0,  0,   0, 51, 64,  0, 56,  0, 127,   0,  0, 40,  88 } },
    /* step 10: unison and mono */
    {24, "Unison Lead",  { 80, 45, 55, 70, 50,  20, 96,  0, 35,   5, 70, 110,  45,   0,  70, 60,  50, 112,   0, 12,  80, 30,  64, 40,   0, 52, 95, 45, 30, 60, 70, 30,    0,  0,  0,  0, 30,  0, 48,  30,  0,  0,  0,  0,   0, 51, 64,  0, 56,  0, 127, 127, 64, 60, 112 } },
    {25, "Super Saw",    { 85, 20, 30, 60, 50,  60, 60,  0,  0,  20, 85, 110,  70,  20,  80, 90,  70, 108,   0, 12,  70, 20,  64, 25,  60, 40, 90, 40,  0, 80, 70, 55,    0,  0,  0,  0,  0,  0,  0,   0,  0,  0,  0,  0,   0, 51, 64,  0, 56,  0, 127,   0, 43, 70, 108 } },
};
#define FACTORY (int)(sizeof(s_factory) / sizeof(s_factory[0]))
#define FACTORY_SET (P_LEVEL + 1)
_Static_assert(P_COUNT <= 128, "stored_t holds up to 128 settings");               /* the settings in the rows above; later ones start as the engine's */

/* Step 18: sounds made from one above with some settings changed, to show off LFO 2 and the matrix.
 * The matrix's sources and destinations are numbers (MS_*, MD_*); an amount of 64 is none, and
 * the amount goes as the square: 64 + 63 * sqrt(fraction). */
typedef struct { uint8_t p, v; } set_t;
static const struct { int slot; const char *name; int base; set_t set[24]; } s_derived[] = {
    /* sample & hold on the filter, faster with the mod wheel */
    {26, "S&H Bleeps", 4, { {P_RESO, 95}, {P_AMP_S, 100}, {P_AMP_R, 60}, {P_FLT_S, 40}, {P_CUTOFF, 60},
        {P_LFO2_RATE, 104}, {P_LFO2_SHAPE, 92},
        {P_MOD1_SRC, MS_LFO2}, {P_MOD1_DST, MD_CUTOFF}, {P_MOD1_AMT, 100},
        {P_MOD2_SRC, MS_WHEEL}, {P_MOD2_DST, MD_LFO2_RATE}, {P_MOD2_AMT, 109},
        {P_DLY_LEVEL, 50}, {P_DLY_TIME, 80}, {P_DLY_FB, 55}, {P_LEVEL, 100}, {0xFF, 0} } },
    /* a square LFO 2 opening and closing the sound, from the start of each note */
    {27, "Trance Gate", 25, { {P_LFO2_RATE, 104}, {P_LFO2_SHAPE, 74}, {P_LFO2_SYNC, 127},
        {P_MOD1_SRC, MS_LFO2}, {P_MOD1_DST, MD_LEVEL}, {P_MOD1_AMT, 127},
        {P_MOD2_SRC, MS_WHEEL}, {P_MOD2_DST, MD_CUTOFF}, {P_MOD2_AMT, 100},
        {P_AMP_R, 50}, {P_LEVEL, 80}, {P_REV_LEVEL, 60}, {0xFF, 0} } },
    /* each note wanders on its own: a touch of pitch, the pulse width and the filter */
    {28, "Drift Pad", 14, { {P_LFO2_RATE, 37}, {P_LFO2_SHAPE, 115}, {P_LFO2_SYNC, 127},
        {P_MOD1_SRC, MS_RANDOM}, {P_MOD1_DST, MD_PITCH}, {P_MOD1_AMT, 69},
        {P_MOD2_SRC, MS_LFO2}, {P_MOD2_DST, MD_PW}, {P_MOD2_AMT, 106},
        {P_MOD3_SRC, MS_LFO2}, {P_MOD3_DST, MD_CUTOFF}, {P_MOD3_AMT, 82},
        {P_MOD4_SRC, MS_LFO2}, {P_MOD4_DST, MD_PITCH}, {P_MOD4_AMT, 68}, {0xFF, 0} } },
    /* vibrato that grows as a note is held; play harder for a brighter note */
    {29, "Singing Lead", 15, { {P_LFO2_RATE, 96}, {P_LFO2_SYNC, 127}, {P_LFO2_FADE, 57},
        {P_MOD1_SRC, MS_LFO2}, {P_MOD1_DST, MD_PITCH}, {P_MOD1_AMT, 74},
        {P_MOD2_SRC, MS_VEL}, {P_MOD2_DST, MD_CUTOFF}, {P_MOD2_AMT, 96},
        {P_MOD3_SRC, MS_LFO2}, {P_MOD3_DST, MD_LEVEL}, {P_MOD3_AMT, 72},
        {P_VEL_AMP, 100}, {P_CUTOFF, 62}, {0xFF, 0} } },
    /* step 19: osc 2 synced, its pitch swept by the filter envelope (and the mod wheel) */
    {30, "Sync Lead", 5, { {P_SYNC, 127}, {P_MIX, 110}, {P_OSC2_WAVE, 0}, {P_FLT_A, 0}, {P_FLT_D, 70}, {P_FLT_S, 20},
        {P_MOD1_SRC, MS_FENV}, {P_MOD1_DST, MD_OSC2}, {P_MOD1_AMT, 127},
        {P_MOD2_SRC, MS_FIXED}, {P_MOD2_DST, MD_OSC2}, {P_MOD2_AMT, 100},
        {P_MOD3_SRC, MS_WHEEL}, {P_MOD3_DST, MD_OSC2}, {P_MOD3_AMT, 112},
        {P_DRIVE, 45}, {P_DLY_LEVEL, 40}, {0xFF, 0} } },
    /* two triangles a long way apart, ring-modulated: clangorous */
    {31, "Ring Bell", 18, { {P_OSC1_WAVE, 127}, {P_OSC2_WAVE, 127}, {P_MIX, 64}, {P_RING, 127}, {P_OSC2_OCT, 127},
        {P_MOD1_SRC, MS_FIXED}, {P_MOD1_DST, MD_OSC2}, {P_MOD1_AMT, 113},
        {P_MOD2_SRC, MS_WHEEL}, {P_MOD2_DST, MD_OSC2}, {P_MOD2_AMT, 84},
        {P_REV_LEVEL, 80}, {P_LEVEL, 127}, {0xFF, 0} } },
    /* step 20 (room at last): hard drive after the filter; play harder for more */
    {32, "Fuzz Bass", 1, { {P_DRIVE, 100}, {P_DRIVE_TYPE, 127}, {P_RESO, 50},
        {P_MOD1_SRC, MS_VEL}, {P_MOD1_DST, MD_DRIVE}, {P_MOD1_AMT, 96}, {0xFF, 0} } },
    /* sync wobbled by LFO 2, faster with the mod wheel, warm drive */
    {33, "Sync Growl", 9, { {P_SYNC, 127}, {P_MIX, 100}, {P_LFO2_RATE, 80}, {P_LFO2_SYNC, 127},
        {P_MOD1_SRC, MS_LFO2}, {P_MOD1_DST, MD_OSC2}, {P_MOD1_AMT, 100},
        {P_MOD2_SRC, MS_FIXED}, {P_MOD2_DST, MD_OSC2}, {P_MOD2_AMT, 105},
        {P_MOD3_SRC, MS_WHEEL}, {P_MOD3_DST, MD_LFO2_RATE}, {P_MOD3_AMT, 110},
        {P_DRIVE, 60}, {0xFF, 0} } },
    /* a short chord stab with a dotted echo: for chord memory (one finger, whole chords) */
    {34, "Dub Chord", 17, { {P_AMP_D, 55}, {P_AMP_S, 0}, {P_AMP_R, 45}, {P_FLT_D, 50}, {P_CUTOFF, 70}, {P_RESO, 45},
        {P_DLY_LEVEL, 75}, {P_DLY_TIME, 100}, {P_DLY_FB, 75}, {P_REV_LEVEL, 45}, {P_CHORUS, 50},
        {P_MOD1_SRC, MS_VEL}, {P_MOD1_DST, MD_CUTOFF}, {P_MOD1_AMT, 92}, {P_LEVEL, 120}, {0xFF, 0} } },
    /* step 25: for the XY pad. Left and right sweep the ladder filter over 3 octaves either way; up and
     * down, its resonance. In the centre: the sound as saved */
    {35, "Pad Sweep", 0, { {P_FILTER_TYPE, 48}, {P_CUTOFF, 62}, {P_RESO, 60}, {P_FENV, 40}, {P_CHORUS, 45},
        {P_MOD1_SRC, MS_PAD_X}, {P_MOD1_DST, MD_CUTOFF}, {P_MOD1_AMT, 108},
        {P_MOD2_SRC, MS_PAD_Y}, {P_MOD2_DST, MD_RESO}, {P_MOD2_AMT, 106},
        {P_DLY_LEVEL, 35}, {P_REV_LEVEL, 50}, {0xFF, 0} } },
    /* osc 2 synced: left and right sweep its pitch (the classic sync scream); up adds ring mod and drive */
    {36, "Pad Mangle", 5, { {P_SYNC, 127}, {P_MIX, 105}, {P_OSC2_WAVE, 0}, {P_DRIVE, 35},
        {P_MOD1_SRC, MS_PAD_X}, {P_MOD1_DST, MD_OSC2}, {P_MOD1_AMT, 118},
        {P_MOD2_SRC, MS_FIXED}, {P_MOD2_DST, MD_OSC2}, {P_MOD2_AMT, 100},
        {P_MOD3_SRC, MS_PAD_Y}, {P_MOD3_DST, MD_RING}, {P_MOD3_AMT, 112},
        {P_MOD4_SRC, MS_PAD_Y}, {P_MOD4_DST, MD_DRIVE}, {P_MOD4_AMT, 110},
        {P_DLY_LEVEL, 35}, {0xFF, 0} } },
};
#define DERIVED (int)(sizeof(s_derived) / sizeof(s_derived[0]))

static int factory_of(int slot)                 /* its factory sound in s_factory, -1 none */
{
    for (int i = 0; i < FACTORY; i++) if (s_factory[i].slot == slot) return i;
    return -1;
}
static int derived_of(int slot)
{
    for (int i = 0; i < DERIVED; i++) if (s_derived[i].slot == slot) return i;
    return -1;
}

static patch_t s_p[PATCH_SLOTS];
#define STORE_VOL (-1001)                       /* a store job: the master volume (step 13) */
#define STORE_PAT (-2000)                       /* ... and -2000 - n: sequencer pattern n (step 16) */
#define STORE_PERF (-3000)                      /* ... and -3000 - n: performance n (step 17) */
#define STORE_GUIDE (-1002)                     /* a store job: the keyboard guide (step 39) */
static patch_guide_t s_guide = { 1, 0, 0, 0 };   /* chord names on, no scale */
/* the master volume, and as last saved. Step 37: on the board, with nothing saved, it starts at -30 dB
 * (fader 75), not loud into a power amp; the PC tests keep the engine's own default (-2.3 dB). */
#ifdef ESP_PLATFORM
#define VOL_START 75
#else
#define VOL_START 123
#endif
static uint8_t s_vol = VOL_START, s_vol_saved = VOL_START;
static volatile bool s_vol_live;                /* step 37c: the saved level has been sent to the engine */

/* step 37: a level saved on the old fader curve ((v/127)^2), on the new one (even dB steps): as loud */
static __attribute__((unused)) uint8_t vol_from_old(uint8_t v)
{
    if (!v) return 0;
    float db = 40.0f * log10f(v / 127.0f);                  /* the old curve */
    int n = (int)lrintf(1.0f + 126.0f * (db + 72.0f) / 72.0f);
    return (uint8_t)(n < 1 ? 1 : n > 127 ? 127 : n);
}

/* the settings' names in a backup file (step 11): fixed, whatever the screen calls them */
static const char *const s_key[P_COUNT] = {
    [P_CUTOFF] = "cutoff",
    [P_RESO] = "resonance",
    [P_FENV] = "filter_env",
    [P_KEYTRACK] = "key_track",
    [P_MIX] = "osc_mix",
    [P_DETUNE] = "detune",
    [P_LFO_RATE] = "lfo_rate",
    [P_LFO_FILTER] = "lfo_filter",
    [P_GLIDE] = "glide",
    [P_AMP_A] = "amp_attack",
    [P_AMP_D] = "amp_decay",
    [P_AMP_S] = "amp_sustain",
    [P_AMP_R] = "amp_release",
    [P_FLT_A] = "filter_attack",
    [P_FLT_D] = "filter_decay",
    [P_FLT_S] = "filter_sustain",
    [P_FLT_R] = "filter_release",
    [P_VOLUME] = "volume",
    [P_LFO_SHAPE] = "lfo_shape",
    [P_BEND_RANGE] = "bend_range",
    [P_VEL_AMP] = "vel_loudness",
    [P_VEL_FILTER] = "vel_filter",
    [P_OSC2_OCT] = "osc2_octave",
    [P_VIB_DEPTH] = "wheel_vibrato",
    [P_CHORUS] = "chorus",
    [P_CHORUS_RATE] = "chorus_rate",
    [P_DLY_TIME] = "delay_time",
    [P_DLY_FB] = "delay_repeats",
    [P_DLY_LEVEL] = "delay_level",
    [P_REV_TIME] = "reverb_time",
    [P_REV_TONE] = "reverb_tone",
    [P_REV_LEVEL] = "reverb_level",
    [P_OSC1_WAVE] = "osc1_wave",
    [P_OSC2_WAVE] = "osc2_wave",
    [P_PW] = "pulse_width",
    [P_PWM] = "lfo_width",
    [P_SUB] = "sub_osc",
    [P_NOISE] = "noise",
    [P_FILTER_TYPE] = "filter_type",
    [P_WHEEL_FILTER] = "wheel_filter",
    [P_WHEEL_WAH] = "wheel_wah",
    [P_AT_VIB] = "touch_vibrato",
    [P_AT_FILTER] = "touch_filter",
    [P_AT_WAH] = "touch_wah",
    [P_ARP] = "arp",
    [P_ARP_TEMPO] = "arp_tempo",
    [P_ARP_DIV] = "arp_note_value",
    [P_ARP_OCT] = "arp_octaves",
    [P_ARP_GATE] = "arp_note_length",
    [P_ARP_LATCH] = "arp_latch",
    [P_ARP_SYNC] = "arp_sync",
    [P_VOICE_MODE] = "voices",
    [P_UNISON] = "unison",
    [P_UNI_DETUNE] = "unison_detune",
    [P_LEVEL] = "patch_level",
    [P_LFO2_RATE] = "lfo2_rate",                 /* step 18 */
    [P_LFO2_SHAPE] = "lfo2_shape",
    [P_LFO2_SYNC] = "lfo2_start",
    [P_LFO2_FADE] = "lfo2_fade_in",
#define MOD_KEYS(n) [P_MOD##n##_SRC] = "mod" #n "_from", [P_MOD##n##_DST] = "mod" #n "_to", [P_MOD##n##_AMT] = "mod" #n "_amount",
    MOD_KEYS(1) MOD_KEYS(2) MOD_KEYS(3) MOD_KEYS(4) MOD_KEYS(5) MOD_KEYS(6)
#undef MOD_KEYS
    [P_SYNC] = "osc2_sync",                      /* step 19 */
    [P_RING] = "ring_mod",
    [P_DRIVE] = "drive",
    [P_DRIVE_TYPE] = "drive_type",
};
static int s_cur[ENGINE_PARTS];                 /* each part's patch (step 17: Part B's too) */
static uint8_t s_loaded[ENGINE_PARTS][P_COUNT]; /* each part's sound as loaded (or saved): "edited" compares with it */

/* Performances (step 17): the two parts' patches and how they're played together */
typedef struct {
    bool used;
    char name[PERF_NAME + 1];
    synth_parts_t parts;
    uint8_t slot[ENGINE_PARTS];
} perf_t;
static perf_t s_perf[PERFS];
static int s_perf_cur = -1;
static synth_parts_t s_parts = { PARTS_SINGLE, 60, { 0, 0 }, 0, { 0, 0 } };   /* as last set: kept for the next start */
static int edit_part(void) { return synth_edit_part(); }

static void factory_into(int slot, patch_t *p)
{
    memset(p, 0, sizeof(*p));
    int f = factory_of(slot), d = derived_of(slot);
    if (f >= 0) {
        p->used = true;
        snprintf(p->name, sizeof(p->name), "%s", s_factory[f].name);
        memcpy(p->v, s_factory[f].v, FACTORY_SET);
        for (int i = FACTORY_SET; i < P_COUNT; i++) p->v[i] = engine_param_initial(i);
    } else if (d >= 0) {
        factory_into(s_derived[d].base, p);
        snprintf(p->name, sizeof(p->name), "%s", s_derived[d].name);
        for (int i = 0; i < 24 && s_derived[d].set[i].p != 0xFF; i++) p->v[s_derived[d].set[i].p] = s_derived[d].set[i].v;
    } else {
        for (int i = 0; i < P_COUNT; i++) p->v[i] = engine_param_initial(i);   /* empty: the starting sound */
    }
}

/* ------------------------------------------------------------ keeping them on the board */
/* In NVS: a format byte, how many settings follow (so patches survive new settings being added),
 * the name, the settings. */
typedef struct __attribute__((packed)) {
    uint8_t format;                             /* 1 */
    uint8_t count;
    char name[PATCH_NAME + 1];
    uint8_t v[128];                             /* (up to P_COUNT used) */
} stored_t;

#ifdef ESP_PLATFORM
static QueueHandle_t s_store_q;                 /* slot numbers to write; -1 the current slot; -2-n erase n;
                                                   STORE_ALL every slot (after a restore) */
#define STORE_ALL (-1000)

/* in NVS: a format byte, then these */
typedef struct __attribute__((packed)) {
    uint8_t format;                             /* 1 */
    uint8_t mode, split, slot_b;
    int8_t oct_a, oct_b, balance;
    int8_t pan_a, pan_b;                        /* format 2 (step 22); format 1 had none: centred */
} stored_parts_t;
typedef struct __attribute__((packed)) {
    uint8_t format;                             /* 1 */
    char name[PERF_NAME + 1];
    uint8_t mode, split, slot_a, slot_b;
    int8_t oct_a, oct_b, balance;
    int8_t pan_a, pan_b;                        /* format 2 (step 22) */
} stored_perf_t;

/* the patches the parts are on, and how they're played: started on next time */
static esp_err_t store_cur(nvs_handle_t h)
{
    esp_err_t e = nvs_set_u8(h, "cur", (uint8_t)s_cur[0]);
    stored_parts_t sp = { 2, s_parts.mode, s_parts.split, (uint8_t)s_cur[1], s_parts.oct[0], s_parts.oct[1], s_parts.balance,
                          s_parts.pan[0], s_parts.pan[1] };
    if (e == ESP_OK) e = nvs_set_blob(h, "parts", &sp, sizeof(sp));
    return e;
}

static volatile bool s_store_busy;              /* a job is being written (step 36) */

static void store_task(void *arg)
{
    (void)arg;
    for (;;) {
        int job;
        s_store_busy = false;
        if (xQueueReceive(s_store_q, &job, portMAX_DELAY) != pdTRUE) continue;
        s_store_busy = true;
        nvs_handle_t h;
        if (nvs_open("synth", NVS_READWRITE, &h) != ESP_OK) { ESP_LOGW(TAG, "can't open the settings store"); continue; }
        char key[8];
        esp_err_t e = ESP_OK;
        if (job == STORE_VOL) {
            e = nvs_set_u8(h, "vol2", s_vol);                /* step 37: the new curve, its own key */
        } else if (job == STORE_GUIDE) {
            patch_guide_t g = s_guide;
            uint8_t blob[5] = { 1, g.chords, g.root, g.scale, g.follow };   /* format 1 */
            e = nvs_set_blob(h, "guide", blob, sizeof(blob));
        } else if (job <= STORE_PAT && job > STORE_PAT - STEPS_PATTERNS) {
            uint8_t blob[1 + sizeof(pattern_t)];
            blob[0] = 2;                                     /* format: 2 since the drums (step 34) */
            memcpy(blob + 1, steps_pattern(STORE_PAT - job), sizeof(pattern_t));
            snprintf(key, sizeof(key), "q%d", STORE_PAT - job);
            e = nvs_set_blob(h, key, blob, sizeof(blob));
        } else if (job <= STORE_PERF && job > STORE_PERF - PERFS) {
            int n = STORE_PERF - job;
            const perf_t *pf = &s_perf[n];
            snprintf(key, sizeof(key), "f%d", n);
            if (!pf->used) { e = nvs_erase_key(h, key); if (e == ESP_ERR_NVS_NOT_FOUND) e = ESP_OK; }
            else {
                stored_perf_t sp;
                memset(&sp, 0, sizeof(sp));
                sp.format = 2;
                memcpy(sp.name, pf->name, sizeof(sp.name));
                sp.mode = pf->parts.mode; sp.split = pf->parts.split;
                sp.slot_a = pf->slot[0]; sp.slot_b = pf->slot[1];
                sp.oct_a = pf->parts.oct[0]; sp.oct_b = pf->parts.oct[1]; sp.balance = pf->parts.balance;
                sp.pan_a = pf->parts.pan[0]; sp.pan_b = pf->parts.pan[1];
                e = nvs_set_blob(h, key, &sp, sizeof(sp));
            }
        } else if (job == STORE_ALL) {
            for (int i = 0; i < PATCH_SLOTS && e == ESP_OK; i++) {
                snprintf(key, sizeof(key), "p%02d", i);
                if (!s_p[i].used) { e = nvs_erase_key(h, key); if (e == ESP_ERR_NVS_NOT_FOUND) e = ESP_OK; continue; }
                stored_t st;
                memset(&st, 0, sizeof(st));
                st.format = 1;
                st.count = P_COUNT;
                memcpy(st.name, s_p[i].name, sizeof(st.name));
                memcpy(st.v, s_p[i].v, P_COUNT);
                e = nvs_set_blob(h, key, &st, offsetof(stored_t, v) + P_COUNT);
            }
            for (int i = 0; i < PERFS && e == ESP_OK; i++) {   /* the performances too (after a restore) */
                const perf_t *pf = &s_perf[i];
                snprintf(key, sizeof(key), "f%d", i);
                if (!pf->used) { e = nvs_erase_key(h, key); if (e == ESP_ERR_NVS_NOT_FOUND) e = ESP_OK; continue; }
                stored_perf_t sp;
                memset(&sp, 0, sizeof(sp));
                sp.format = 2;
                memcpy(sp.name, pf->name, sizeof(sp.name));
                sp.mode = pf->parts.mode; sp.split = pf->parts.split;
                sp.slot_a = pf->slot[0]; sp.slot_b = pf->slot[1];
                sp.oct_a = pf->parts.oct[0]; sp.oct_b = pf->parts.oct[1]; sp.balance = pf->parts.balance;
                sp.pan_a = pf->parts.pan[0]; sp.pan_b = pf->parts.pan[1];
                e = nvs_set_blob(h, key, &sp, sizeof(sp));
            }
            if (e == ESP_OK) e = store_cur(h);
        } else if (job == -1) {
            e = store_cur(h);
        } else if (job <= -2) {
            snprintf(key, sizeof(key), "p%02d", -2 - job);
            e = nvs_erase_key(h, key);
            if (e == ESP_ERR_NVS_NOT_FOUND) e = ESP_OK;
        } else {
            stored_t st;
            memset(&st, 0, sizeof(st));
            st.format = 1;
            st.count = P_COUNT;
            memcpy(st.name, s_p[job].name, sizeof(st.name));
            memcpy(st.v, s_p[job].v, P_COUNT);
            snprintf(key, sizeof(key), "p%02d", job);
            e = nvs_set_blob(h, key, &st, offsetof(stored_t, v) + P_COUNT);
        }
        if (e == ESP_OK) e = nvs_commit(h);
        nvs_close(h);
        if (e != ESP_OK) ESP_LOGW(TAG, "couldn't save (%s)", esp_err_to_name(e));
    }
}

static void store(int job)
{
    if (s_store_q) xQueueSend(s_store_q, &job, 0);
}
#else
static void store(int job) { (void)job; }
#endif

/* ------------------------------------------------------------ public */
void patch_init(void)
{
    s_vol_live = false;                         /* step 37c: (patch_start says when) */
    s_guide = (patch_guide_t){ 1, 0, SC_OFF, 0 };   /* step 39 */
    for (int i = 0; i < PATCH_SLOTS; i++) factory_into(i, &s_p[i]);
    s_cur[0] = 0;
    s_cur[1] = 1;                                   /* Part B starts on Fat Bass */
    memset(s_perf, 0, sizeof(s_perf));
    s_perf_cur = -1;
    s_parts = (synth_parts_t){ PARTS_SINGLE, 60, { 0, 0 }, 0, { 0, 0 } };
#ifdef ESP_PLATFORM
    nvs_handle_t h;
    int saved = 0;
    if (nvs_open("synth", NVS_READONLY, &h) == ESP_OK) {
        uint8_t cur;
        if (nvs_get_u8(h, "cur", &cur) == ESP_OK && cur < PATCH_SLOTS) s_cur[0] = cur;
        stored_parts_t sp;                                  /* step 17 */
        size_t plen = sizeof(sp);
        memset(&sp, 0, sizeof(sp));                         /* (a format 1 blob is 2 bytes shorter: centred) */
        if (nvs_get_blob(h, "parts", &sp, &plen) == ESP_OK &&
            ((plen == sizeof(sp) && sp.format == 2) || (plen == sizeof(sp) - 2 && sp.format == 1))) {
            s_parts.mode = sp.mode <= PARTS_LAYER ? sp.mode : PARTS_SINGLE;
            s_parts.split = sp.split <= 127 ? sp.split : 60;
            s_parts.oct[0] = sp.oct_a < -2 || sp.oct_a > 2 ? 0 : sp.oct_a;
            s_parts.oct[1] = sp.oct_b < -2 || sp.oct_b > 2 ? 0 : sp.oct_b;
            s_parts.balance = sp.balance < -12 || sp.balance > 12 ? 0 : sp.balance;
            s_parts.pan[0] = sp.pan_a < -100 || sp.pan_a > 100 ? 0 : sp.pan_a;
            s_parts.pan[1] = sp.pan_b < -100 || sp.pan_b > 100 ? 0 : sp.pan_b;
            if (sp.slot_b < PATCH_SLOTS) s_cur[1] = sp.slot_b;
        }
        for (int i = 0; i < PERFS; i++) {
            char key[4];
            stored_perf_t sf;
            size_t len = sizeof(sf);
            snprintf(key, sizeof(key), "f%d", i);
            memset(&sf, 0, sizeof(sf));
            if (nvs_get_blob(h, key, &sf, &len) != ESP_OK) continue;
            if (!((len == sizeof(sf) && sf.format == 2) || (len == sizeof(sf) - 2 && sf.format == 1))) continue;
            perf_t *pf = &s_perf[i];
            pf->used = true;
            sf.name[PERF_NAME] = 0;
            memcpy(pf->name, sf.name, sizeof(pf->name));
            pf->parts = (synth_parts_t){ sf.mode <= PARTS_LAYER ? sf.mode : PARTS_SINGLE, sf.split & 0x7F, { sf.oct_a, sf.oct_b }, sf.balance,
                                         { sf.pan_a < -100 || sf.pan_a > 100 ? 0 : sf.pan_a, sf.pan_b < -100 || sf.pan_b > 100 ? 0 : sf.pan_b } };
            pf->slot[0] = sf.slot_a < PATCH_SLOTS ? sf.slot_a : 0;
            pf->slot[1] = sf.slot_b < PATCH_SLOTS ? sf.slot_b : 0;
        }
        uint8_t gb[5];                                      /* step 39 */
        size_t glen = sizeof(gb);
        if (nvs_get_blob(h, "guide", gb, &glen) == ESP_OK && glen == sizeof(gb) && gb[0] == 1)
            s_guide = (patch_guide_t){ gb[1] ? 1 : 0, gb[2] % 12, gb[3] < SC_COUNT ? gb[3] : 0, gb[4] ? 1 : 0 };
        uint8_t vol;
        if (nvs_get_u8(h, "vol2", &vol) == ESP_OK && vol <= 127) s_vol = s_vol_saved = vol;   /* step 37 */
        else if (nvs_get_u8(h, "vol", &vol) == ESP_OK && vol <= 127) {    /* saved on the old curve */
            s_vol = vol_from_old(vol);
            s_vol_saved = 255;                              /* (saved again, as "vol2", once it's settled) */
        }
        ESP_LOGI(TAG, "master volume: %d (%.0f dB)%s", s_vol, s_vol ? (double)ENGINE_MASTER_DB(s_vol) : -999.0,
                 s_vol_saved == s_vol ? " as saved" : s_vol_saved == 255 ? " from the old fader curve" : "");
        for (int i = 0; i < STEPS_PATTERNS; i++) {         /* the sequencer's patterns (step 16) */
            char key[4];
            uint8_t blob[1 + sizeof(pattern_t)];
            size_t len = sizeof(blob);
            snprintf(key, sizeof(key), "q%d", i);
            if (nvs_get_blob(h, key, blob, &len) != ESP_OK) continue;
            if (len == sizeof(blob) && blob[0] == 2)
                memcpy(steps_pattern(i), blob + 1, sizeof(pattern_t));
            else if (len == 1 + STEPS_PATTERN_V1_SIZE && blob[0] == 1) {   /* saved before step 34: */
                pattern_t *q = steps_pattern(i);                          /* its notes, and no drums */
                memcpy(q, blob + 1, STEPS_PATTERN_V1_SIZE);
                memset(q->drums, 0, sizeof(q->drums));
                memset(q->drum_acc, 0, sizeof(q->drum_acc));
            }
        }
        for (int i = 0; i < PATCH_SLOTS; i++) {
            char key[8];
            snprintf(key, sizeof(key), "p%02d", i);
            stored_t st;
            size_t len = sizeof(st);
            memset(&st, 0, sizeof(st));
            if (nvs_get_blob(h, key, &st, &len) != ESP_OK || st.format != 1) continue;
            patch_t *p = &s_p[i];
            factory_into(i, p);                     /* settings it doesn't have: as the factory/starting sound */
            int n = st.count < P_COUNT ? st.count : P_COUNT;
            memcpy(p->v, st.v, (size_t)n);
            if (n <= P_LEVEL) p->v[P_LEVEL] = st.v[P_VOLUME];   /* saved before step 13: its volume is its level */
            st.name[PATCH_NAME] = 0;
            memcpy(p->name, st.name, sizeof(p->name));
            p->used = true;
            saved++;
        }
        nvs_close(h);
    }
    ESP_LOGI(TAG, "%d saved patch%s, starting on %d (Part B %d)", saved, saved == 1 ? "" : "es", s_cur[0] + 1, s_cur[1] + 1);
    s_store_q = xQueueCreate(8, sizeof(int));
    xTaskCreate(store_task, "patch_store", 4096, NULL, 2, NULL);   /* an internal-RAM stack, for flash writes */
#endif
}

/* Step 37c: the screen starts (and its 200 ms watch with it) before the sound does, by about 1.5 s. Until
 * the saved volume has reached the engine, the watch mustn't read the engine's default as a new level -
 * it did, and saved it: the volume always came back at the default. */
#ifndef ESP_PLATFORM
void patch_test_saved_volume(uint8_t v) { s_vol = s_vol_saved = v; }   /* PC tests: as if read from flash */
#endif

void patch_start(void)
{
    synth_set_master(s_vol);                    /* the master volume as it was left (step 13) */
    synth_set_parts(&s_parts);                  /* Single, Split or Layer, as left (step 17) */
    patch_load_part(1, s_cur[1]);
    patch_load_part(0, s_cur[0]);
    s_vol_live = true;                          /* step 37c: from here the watch may follow the engine */
}

/* the sequencer's patterns: saved when they've been left alone for 2 s (called every 200 ms) */
void patch_steps_watch(void)
{
    static uint32_t last;
    static int still;
    uint32_t d = steps_dirty();
    if (!d) { still = 0; last = 0; return; }
    if (d != last) { last = d; still = 0; return; }
    unsigned ch = steps_changes();
    static unsigned last_ch;
    if (ch != last_ch && !steps_playing()) { last_ch = ch; still = 0; return; }
    last_ch = ch;
    if (++still < 10) return;
    for (int i = 0; i < STEPS_PATTERNS; i++) if (d & (1u << i)) store(STORE_PAT - i);
    steps_clean(d);
    last = 0;
    still = 0;
}

/* step 36: the patterns and volume not yet saved (they wait to settle), saved now, and every
 * save finished: before switching to the player, which restarts */
void patch_flush(void)
{
    if (!s_vol_live) return;                        /* step 37c: (nothing to save before the start) */
    uint32_t d = steps_dirty();
    for (int i = 0; i < STEPS_PATTERNS; i++) if (d & (1u << i)) store(STORE_PAT - i);
    steps_clean(d);
    int v = engine_param_value(P_VOLUME);
    if (v != s_vol_saved) { s_vol = (uint8_t)v; s_vol_saved = s_vol; store(STORE_VOL); }
#ifdef ESP_PLATFORM
    for (int pass = 0; pass < 2; pass++) {              /* twice: a job just taken may not show as busy yet */
        for (int t = 0; t < 150 && s_store_q && (uxQueueMessagesWaiting(s_store_q) || s_store_busy); t++)
            vTaskDelay(pdMS_TO_TICKS(20));              /* up to 3 s */
        vTaskDelay(pdMS_TO_TICKS(50));
    }
#endif
}

/* the master volume: remembered when it has stayed put for a moment (called every 200 ms) */
void patch_volume_watch(void)
{
    static int still;
    if (!s_vol_live || !synth_settled()) return;    /* step 37c: not before the saved level is in the engine */
    int v = engine_param_value(P_VOLUME);
    if (v != s_vol) { s_vol = (uint8_t)v; still = 0; return; }
    if (s_vol != s_vol_saved && ++still >= 10) {    /* 2 s */
        s_vol_saved = s_vol;
        store(STORE_VOL);
    }
}

void patch_guide(patch_guide_t *g) { *g = s_guide; }            /* step 39 */
void patch_set_guide(const patch_guide_t *g)
{
    if (!memcmp(g, &s_guide, sizeof(s_guide))) return;
    s_guide = *g;
    store(STORE_GUIDE);
}

int patch_current(void) { return s_cur[edit_part()]; }
int patch_current_part(int part) { return s_cur[part ? 1 : 0]; }
bool patch_used(int i) { return i >= 0 && i < PATCH_SLOTS && s_p[i].used; }
const char *patch_name(int i) { return (i >= 0 && i < PATCH_SLOTS) ? s_p[i].name : ""; }

bool patch_has_factory(int i) { return factory_of(i) >= 0 || derived_of(i) >= 0; }

bool patch_factory(int i)
{
    if (i < 0 || i >= PATCH_SLOTS || !patch_has_factory(i)) return false;
    patch_t f;
    factory_into(i, &f);
    if (strcmp(s_p[i].name, f.name)) return false;
    for (int k = 0; k < P_COUNT; k++)
        if (k != P_VOLUME && s_p[i].v[k] != f.v[k]) return false;
    return true;
}

/* step 26: a sound being tried (a random one) has a name of its own until it's saved or another loads */
static char s_work[ENGINE_PARTS][PATCH_NAME + 1];
void patch_try(const uint8_t v[P_COUNT], const char *name)
{
    const int part = edit_part();
    synth_load_part(part, v);
    snprintf(s_work[part], sizeof(s_work[part]), "%s", name ? name : "");
}
const char *patch_working_name(void) { return s_work[edit_part()]; }

void patch_load_part(int part, int i)
{
    if (i < 0 || i >= PATCH_SLOTS || part < 0 || part >= ENGINE_PARTS) return;
    s_work[part][0] = 0;
    synth_load_part(part, s_p[i].v);
    memcpy(s_loaded[part], s_p[i].v, P_COUNT);
    if (i != s_cur[part]) { s_cur[part] = i; store(-1); }
    ESP_LOGI(TAG, "part %c, patch %d: %s", 'A' + part, i + 1, s_p[i].used ? s_p[i].name : "(empty)");
}
void patch_load(int i) { patch_load_part(edit_part(), i); }

void patch_save(int i, const char *name)
{
    if (i < 0 || i >= PATCH_SLOTS) return;
    patch_t *p = &s_p[i];
    const int part = edit_part();
    for (int k = 0; k < P_COUNT; k++) p->v[k] = (uint8_t)engine_param_value_part(part, k);
    snprintf(p->name, sizeof(p->name), "%s", name && name[0] ? name : "Untitled");
    p->used = true;
    memcpy(s_loaded[part], p->v, P_COUNT);
    s_work[part][0] = 0;
    store(i);
    if (i != s_cur[part]) { s_cur[part] = i; store(-1); }
    ESP_LOGI(TAG, "saved patch %d: %s", i + 1, p->name);
}

bool patch_edited_part(int part)
{
    if (part < 0 || part >= ENGINE_PARTS) return false;
    if (!synth_settled()) return false;             /* a patch still on its way to the engine */
    for (int k = 0; k < P_COUNT; k++)
        if (k != P_VOLUME && engine_param_value_part(part, k) != s_loaded[part][k]) return true;   /* the master isn't the patch's */
    return false;
}
bool patch_edited(void) { return patch_edited_part(edit_part()); }

/* ------------------------------------------------------------ the parts and performances (step 17) */
void patch_parts_changed(void)
{
    synth_get_parts(&s_parts);
    store(-1);
}

bool perf_used(int i) { return i >= 0 && i < PERFS && s_perf[i].used; }
const char *perf_name(int i) { return perf_used(i) ? s_perf[i].name : ""; }
int perf_current(void) { return s_perf_cur; }
int perf_slot(int i, int part) { return perf_used(i) ? s_perf[i].slot[part ? 1 : 0] : -1; }
const synth_parts_t *perf_parts(int i) { return perf_used(i) ? &s_perf[i].parts : NULL; }

static const char *slot_name(int slot, char *buf, int cap)
{
    if (slot < 0 || slot >= PATCH_SLOTS) slot = 0;
    if (s_p[slot].used) return s_p[slot].name;
    snprintf(buf, (size_t)cap, "Slot %d", (slot & 63) + 1);
    return buf;
}

/* a name from what's in it: "Fat Bass / Lead" for a split (left hand first), "Strings + Soft Pad" */
void perf_auto_name(const synth_parts_t *pp, int slot_a, int slot_b, char *out, int cap)
{
    char a[20], b[20];
    const char *na = slot_name(slot_a, a, sizeof a), *nb = slot_name(slot_b, b, sizeof b);
    if (pp->mode == PARTS_SPLIT) snprintf(out, (size_t)cap, "%s / %s", nb, na);
    else if (pp->mode == PARTS_LAYER) snprintf(out, (size_t)cap, "%s + %s", na, nb);
    else snprintf(out, (size_t)cap, "%s", na);
}

void perf_save(int i)
{
    if (i < 0 || i >= PERFS) return;
    perf_t *pf = &s_perf[i];
    synth_get_parts(&pf->parts);
    pf->slot[0] = (uint8_t)s_cur[0];
    pf->slot[1] = (uint8_t)s_cur[1];
    perf_auto_name(&pf->parts, s_cur[0], s_cur[1], pf->name, sizeof(pf->name));
    pf->used = true;
    s_perf_cur = i;
    store(STORE_PERF - i);
    ESP_LOGI(TAG, "saved performance %d: %s", i + 1, pf->name);
}

void perf_recall(int i)
{
    if (!perf_used(i)) return;
    const perf_t *pf = &s_perf[i];
    synth_set_parts(&pf->parts);
    s_parts = pf->parts;
    patch_load_part(1, pf->slot[1]);
    patch_load_part(0, pf->slot[0]);
    store(-1);
    s_perf_cur = i;
    ESP_LOGI(TAG, "performance %d: %s", i + 1, pf->name);
}

void perf_clear(int i)
{
    if (i < 0 || i >= PERFS) return;
    memset(&s_perf[i], 0, sizeof(s_perf[i]));
    if (s_perf_cur == i) s_perf_cur = -1;
    store(STORE_PERF - i);
}

void patch_factory_restore(int i)
{
    if (i < 0 || i >= PATCH_SLOTS) return;
    factory_into(i, &s_p[i]);
    store(-2 - i);
}

/* ------------------------------------------------------------ backup to a file (step 11) */
#include <ctype.h>
#include <stdlib.h>

int patch_export(const char *path, char *msg, int cap)
{
    FILE *f = fopen(path, "w");
    if (!f) { snprintf(msg, (size_t)cap, "Couldn't write to the card"); return -1; }
    fprintf(f, "# Amber 16 patches, format 1\n"
               "# One [slot N] section per patch (slots 1-%d). Settings are 0-127; any left out keep\n"
               "# their defaults when the file is restored. Lines starting with # are ignored.\n", PATCH_SLOTS);
    int n = 0;
    for (int i = 0; i < PATCH_SLOTS; i++) {
        if (!s_p[i].used) continue;
        fprintf(f, "\n[slot %d]\nname = %s\n", i + 1, s_p[i].name);
        for (int k = 0; k < P_COUNT; k++) fprintf(f, "%s = %d\n", s_key[k], s_p[i].v[k]);
        n++;
    }
    /* the performances (step 17): patches by slot number (1-32), split as a MIDI note number */
    static const char *const modes[3] = { "single", "split", "layer" };
    int nperf = 0;
    for (int i = 0; i < PERFS; i++) {
        const perf_t *pf = &s_perf[i];
        if (!pf->used) continue;
        fprintf(f, "\n[performance %d]\nname = %s\nmode = %s\npatch_a = %d\npatch_b = %d\nsplit = %d\noctave_a = %d\noctave_b = %d\nbalance = %d\npan_a = %d\npan_b = %d\n",
                i + 1, pf->name, modes[pf->parts.mode <= PARTS_LAYER ? pf->parts.mode : 0], pf->slot[0] + 1, pf->slot[1] + 1,
                pf->parts.split, pf->parts.oct[0], pf->parts.oct[1], pf->parts.balance, pf->parts.pan[0], pf->parts.pan[1]);
        nperf++;
    }
    /* the sequencer's patterns (step 16): "steps" is a note per step (A1, C#2 ...) or - for a rest,
     * with a for accent and s for slide after it: "A1a G1 - C2as" */
    static const char *const nm[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    for (int i = 0; i < STEPS_PATTERNS; i++) {
        const pattern_t *q = steps_pattern(i);
        fprintf(f, "\n[pattern %d]\nbpm = %d\nlength = %d\nnote_length = %d\nswing = %d\nsteps =", i + 1, q->bpm, q->len, q->gate, q->swing);
        for (int k = 0; k < STEPS_MAX; k++) {
            const step_t *st = &q->s[k];
            if (!(st->flags & ST_ON)) { fprintf(f, " -"); continue; }
            fprintf(f, " %s%d%s%s", nm[st->note % 12], st->note / 12 - 1, (st->flags & ST_ACCENT) ? "a" : "", (st->flags & ST_SLIDE) ? "s" : "");
        }
        fprintf(f, "\n");
        /* step 34: the drum part, a line for each drum that plays: x a hit, X accented, - a rest */
        for (int d = 0; d < DRUM_COUNT; d++) {
            uint16_t bit = (uint16_t)(1u << d);
            bool any = false;
            for (int k = 0; k < STEPS_MAX; k++) any |= (q->drums[k] & bit) != 0;
            if (!any) continue;
            char row[STEPS_MAX + 1];
            for (int k = 0; k < STEPS_MAX; k++) row[k] = !(q->drums[k] & bit) ? '-' : (q->drum_acc[k] & bit) ? 'X' : 'x';
            row[STEPS_MAX] = 0;
            fprintf(f, "drum_%s = %s\n", drum_key(d), row);
        }
    }
    bool ok = !ferror(f);
    if (fclose(f) != 0) ok = false;
    if (!ok) { snprintf(msg, (size_t)cap, "Writing to the card failed (full?)"); return -1; }
    if (nperf) snprintf(msg, (size_t)cap, "Backed up %d patch%s, %d performance%s and the patterns", n, n == 1 ? "" : "es", nperf, nperf == 1 ? "" : "s");
    else snprintf(msg, (size_t)cap, "Backed up %d patch%s and the patterns", n, n == 1 ? "" : "es");
    return n;
}

static char *trim(char *s)
{
    while (*s && isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

int patch_import(const char *path, char *msg, int cap)
{
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(msg, (size_t)cap, "No backup on the card"); return -1; }
    static patch_t got[PATCH_SLOTS];               /* read it all first: a bad file changes nothing */
    bool have[PATCH_SLOTS] = { false }, level_given[PATCH_SLOTS] = { false };
    int slot = -1, n = 0, bad = 0, pat = -1, npat = 0;
    static pattern_t pgot[STEPS_PATTERNS];
    bool phave[STEPS_PATTERNS] = { false };
    static perf_t fgot[PERFS];
    bool fhave[PERFS] = { false };
    int perf = -1, nperf = 0;
    char line[160];
    while (fgets(line, sizeof(line), f)) {
        char *l = trim(line);
        if (!*l || *l == '#') continue;
        if (*l == '[') {
            int s1;
            slot = -1;
            pat = -1;
            perf = -1;
            if (sscanf(l, "[performance %d]", &s1) == 1 && s1 >= 1 && s1 <= PERFS) {   /* step 17 */
                perf = s1 - 1;
                fgot[perf] = (perf_t){ .used = true, .parts = { PARTS_SINGLE, 60, { 0, 0 }, 0 }, .slot = { 0, 1 } };
                if (!fhave[perf]) nperf++;
                fhave[perf] = true;
                continue;
            }
            if (sscanf(l, "[pattern %d]", &s1) == 1 && s1 >= 1 && s1 <= STEPS_PATTERNS) {   /* step 16 */
                pat = s1 - 1;
                pgot[pat] = *steps_pattern(pat);
                memset(pgot[pat].drums, 0, sizeof(pgot[pat].drums));        /* step 34: only the drums */
                memset(pgot[pat].drum_acc, 0, sizeof(pgot[pat].drum_acc));  /*   the backup lists */
                if (!phave[pat]) npat++;
                phave[pat] = true;
                continue;
            }
            if (sscanf(l, "[slot %d]", &s1) == 1 && s1 >= 1 && s1 <= PATCH_SLOTS) {
                slot = s1 - 1;
                factory_into(slot, &got[slot]);           /* anything missing: the slot's default */
                got[slot].used = true;
                if (!got[slot].name[0]) snprintf(got[slot].name, sizeof(got[slot].name), "Untitled");
                if (!have[slot]) n++;
                have[slot] = true;
            } else bad++;
            continue;
        }
        char *eq = strchr(l, '=');
        if (perf >= 0 && eq) {                               /* a performance's line */
            *eq = 0;
            char *k = trim(l), *v = trim(eq + 1);
            perf_t *pf = &fgot[perf];
            long x = strtol(v, NULL, 10);
            if (!strcmp(k, "name")) snprintf(pf->name, sizeof(pf->name), "%s", v);
            else if (!strcmp(k, "mode")) pf->parts.mode = !strcmp(v, "split") ? PARTS_SPLIT : !strcmp(v, "layer") ? PARTS_LAYER : PARTS_SINGLE;
            else if (!strcmp(k, "patch_a")) pf->slot[0] = (uint8_t)(x < 1 ? 0 : x > PATCH_SLOTS ? PATCH_SLOTS - 1 : x - 1);
            else if (!strcmp(k, "patch_b")) pf->slot[1] = (uint8_t)(x < 1 ? 0 : x > PATCH_SLOTS ? PATCH_SLOTS - 1 : x - 1);
            else if (!strcmp(k, "split")) pf->parts.split = (uint8_t)(x < 0 ? 0 : x > 127 ? 127 : x);
            else if (!strcmp(k, "octave_a")) pf->parts.oct[0] = (int8_t)(x < -2 ? -2 : x > 2 ? 2 : x);
            else if (!strcmp(k, "octave_b")) pf->parts.oct[1] = (int8_t)(x < -2 ? -2 : x > 2 ? 2 : x);
            else if (!strcmp(k, "balance")) pf->parts.balance = (int8_t)(x < -12 ? -12 : x > 12 ? 12 : x);
            else if (!strcmp(k, "pan_a")) pf->parts.pan[0] = (int8_t)(x < -100 ? -100 : x > 100 ? 100 : x);   /* step 22 */
            else if (!strcmp(k, "pan_b")) pf->parts.pan[1] = (int8_t)(x < -100 ? -100 : x > 100 ? 100 : x);
            continue;
        }
        if (pat >= 0 && eq) {                                /* a pattern's line */
            *eq = 0;
            char *k = trim(l), *v = trim(eq + 1);
            pattern_t *q = &pgot[pat];
            long x = strtol(v, NULL, 10);
            if (!strcmp(k, "bpm")) q->bpm = (uint8_t)(x < 40 ? 40 : x > 240 ? 240 : x);
            else if (!strcmp(k, "length")) q->len = (uint8_t)(x < 1 ? 1 : x > STEPS_MAX ? STEPS_MAX : x);
            else if (!strcmp(k, "note_length")) q->gate = (uint8_t)(x < 10 ? 10 : x > 100 ? 100 : x);
            else if (!strcmp(k, "swing")) q->swing = (uint8_t)(x < 50 ? 50 : x > 75 ? 75 : x);
            else if (!strncmp(k, "drum_", 5)) {             /* step 34 */
                int d;
                for (d = 0; d < DRUM_COUNT && strcmp(k + 5, drum_key(d)); d++) {}
                if (d == DRUM_COUNT) continue;              /* a drum from a later version: skip */
                uint16_t bit = (uint16_t)(1u << d);
                for (int i = 0; i < STEPS_MAX && v[i]; i++) {
                    if (v[i] == 'x' || v[i] == 'X') q->drums[i] |= bit;
                    if (v[i] == 'X') q->drum_acc[i] |= bit;
                }
            }
            else if (!strcmp(k, "steps")) {
                char *tok = strtok(v, " \t");
                for (int i = 0; i < STEPS_MAX && tok; i++, tok = strtok(NULL, " \t")) {
                    step_t *st = &q->s[i];
                    if (tok[0] == '-') { st->flags = 0; continue; }
                    static const int base[7] = { 9, 11, 0, 2, 4, 5, 7 };
                    char c = (char)toupper((unsigned char)tok[0]);
                    if (c < 'A' || c > 'G') { st->flags = 0; continue; }
                    int note = base[c - 'A'], j = 1;
                    if (tok[j] == '#') { note++; j++; } else if (tok[j] == 'b') { note--; j++; }
                    int oct = 0, neg = 0;
                    if (tok[j] == '-') { neg = 1; j++; }
                    while (isdigit((unsigned char)tok[j])) oct = oct * 10 + (tok[j++] - '0');
                    note += 12 * ((neg ? -oct : oct) + 1);
                    st->note = (uint8_t)(note < 0 ? 0 : note > 127 ? 127 : note);
                    st->flags = ST_ON;
                    for (; tok[j]; j++) {
                        if (tok[j] == 'a') st->flags |= ST_ACCENT;
                        if (tok[j] == 's') st->flags |= ST_SLIDE;
                    }
                }
            }
            continue;
        }
        if (slot < 0 || !eq) { bad++; continue; }
        *eq = 0;
        char *k = trim(l), *v = trim(eq + 1);
        if (!strcmp(k, "name")) {
            snprintf(got[slot].name, sizeof(got[slot].name), "%s", *v ? v : "Untitled");
            continue;
        }
        int p;
        for (p = 0; p < P_COUNT && strcmp(k, s_key[p]); p++) {}
        if (p == P_COUNT) continue;                       /* a setting from a later version: skip */
        long x = strtol(v, NULL, 10);
        got[slot].v[p] = (uint8_t)(x < 0 ? 0 : x > 127 ? 127 : x);
        if (p == P_LEVEL) level_given[slot] = true;
        if (p == P_VOLUME && !level_given[slot]) got[slot].v[P_LEVEL] = got[slot].v[P_VOLUME];   /* an older backup */
    }
    fclose(f);
    if (!n && !npat && !nperf) { snprintf(msg, (size_t)cap, "The backup on the card has no patches"); return -1; }
    for (int i = 0; i < PATCH_SLOTS; i++) if (have[i]) s_p[i] = got[i];
    for (int i = 0; i < PERFS; i++)
        if (fhave[i]) {
            s_perf[i] = fgot[i];
            if (!s_perf[i].name[0]) perf_auto_name(&s_perf[i].parts, s_perf[i].slot[0], s_perf[i].slot[1], s_perf[i].name, sizeof(s_perf[i].name));
        }
    for (int i = 0; i < STEPS_PATTERNS; i++)
        if (phave[i]) { *steps_pattern(i) = pgot[i]; steps_edited(i); }   /* saved by patch_steps_watch */
#ifdef ESP_PLATFORM
    store(STORE_ALL);
#endif
    patch_load_part(1, s_cur[1]);                         /* the sounds playing, as restored */
    patch_load_part(0, s_cur[0]);
    char fp[32] = "";
    if (nperf) snprintf(fp, sizeof fp, ", %d performance%s", nperf, nperf == 1 ? "" : "s");
    snprintf(msg, (size_t)cap, "Restored %d patch%s%s%s%s", n, n == 1 ? "" : "es", fp, npat ? " and the patterns" : "",
             bad ? " (some lines skipped)" : "");
    return n ? n : npat ? npat : nperf;
}
