/* step 26: random sounds: within range, playable, never silent or screaming; mutate nudges */
#include <stdio.h>
#include <math.h>
#include <string.h>
#include <assert.h>
#include "synth.h"
#include "engine.h"
#include "patch.h"
#include "random.h"

#define SR 48000
static float L[64], R[64];
static void msg(int s, int a, int b) { midi_msg_t m = { 0, (uint8_t)s, (uint8_t)a, (uint8_t)b }; synth_midi(&m); }
static void run(int blocks) { for (int i = 0; i < blocks; i++) synth_render(L, R, NULL, 64); }

/* a chord held for a second and let go: its loudness, and its loudest moment */
static void play(const uint8_t *v, float *rms, float *peak, bool *nan)
{
    msg(0xB0, 123, 0); run(SR / 64);
    synth_load(v); run(4);
    double e = 0; long n = 0; float pk = 0; bool bad = false;
    int notes[3] = { 48, 55, 64 };
    for (int k = 0; k < 3; k++) msg(0x90, notes[k], 100);
    for (int b = 0; b < SR / 64 * 2; b++) {
        if (b == SR / 64) for (int k = 0; k < 3; k++) msg(0x80, notes[k], 0);
        synth_render(L, R, NULL, 64);
        for (int i = 0; i < 64; i++) {
            if (!isfinite(L[i]) || !isfinite(R[i])) bad = true;
            float a = fabsf(L[i]) > fabsf(R[i]) ? fabsf(L[i]) : fabsf(R[i]);
            if (a > pk) pk = a;
            if (b < SR / 64) { e += (double)L[i] * L[i] + (double)R[i] * R[i]; n += 2; }
        }
    }
    *rms = (float)sqrt(e / (double)n); *peak = pk; *nan = bad;
}

int main(void)
{
    synth_init(SR);
    patch_init();
    patch_start();
    run(8);
    uint8_t cur[P_COUNT], v[P_COUNT], w[P_COUNT];
    for (int p = 0; p < P_COUNT; p++) cur[p] = (uint8_t)engine_param_value(p);

    /* the same seed, the same sound */
    rnd_new(RND_BASS, cur, false, 1234, v); rnd_new(RND_BASS, cur, false, 1234, w);
    assert(!memcmp(v, w, P_COUNT));
    rnd_new(RND_BASS, cur, false, 1235, w);
    assert(memcmp(v, w, P_COUNT));

    float worst_quiet = 9, worst_loud = 0;
    int per_family = 12;
    for (int f = RND_ANY; f < RND_FAMILIES; f++) {
        float lo = 9, hi = 0;
        for (int k = 0; k < per_family; k++) {
            int got = rnd_new(f, cur, false, (uint32_t)(f * 1000 + k * 7 + 1), v);
            assert(got > RND_ANY && got < RND_FAMILIES && (f == RND_ANY || got == f));
            for (int p = 0; p < P_COUNT; p++) assert(v[p] <= 127);
            assert(v[P_ARP] == 0 && v[P_VOLUME] == cur[P_VOLUME]);
            float rms, pk; bool nan;
            play(v, &rms, &pk, &nan);
            assert(!nan);
            if (rms < lo) lo = rms;
            if (rms > hi) hi = rms;
            if (rms < 0.004f || rms > 0.45f) printf("  out of range: %s seed %d rms %.4f\n", rnd_family_name(got), k, (double)rms);
        }
        printf("%-5s rms %.3f .. %.3f\n", rnd_family_name(f), (double)lo, (double)hi);
        if (lo < worst_quiet) worst_quiet = lo;
        if (hi > worst_loud) worst_loud = hi;
    }
    assert(worst_quiet > 0.004f && worst_loud < 0.45f);

    /* keep effects: chorus, delay and reverb as they were */
    for (int p = P_FX_FIRST; p < P_FX_FIRST + P_FX_COUNT; p++) cur[p] = (uint8_t)(p * 3 % 128);
    rnd_new(RND_PAD, cur, true, 77, v);
    for (int p = P_FX_FIRST; p < P_FX_FIRST + P_FX_COUNT; p++) assert(v[p] == cur[p]);

    /* mutate: a nudge changes a few settings a little; a shake more, further; the wiring stays */
    rnd_new(RND_LEAD, cur, false, 99, v);
    int sum_n[3] = { 0 }, sum_d[3] = { 0 };
    for (int s = 1; s <= 2; s++)
        for (int k = 0; k < 20; k++) {
            memcpy(w, v, P_COUNT);
            rnd_mutate(w, s, false, (uint32_t)(k + 5));
            for (int p = 0; p < P_COUNT; p++) {
                if (w[p] != v[p]) { sum_n[s]++; sum_d[s] += abs(w[p] - v[p]); }
                if (p == P_ARP || p == P_VOICE_MODE || p == P_LEVEL || p == P_VOLUME) assert(w[p] == v[p]);
            }
            for (int i = 0; i < MOD_SLOTS; i++) assert(w[P_MOD_SRC(i)] == v[P_MOD_SRC(i)] && w[P_MOD_DST(i)] == v[P_MOD_DST(i)]);
        }
    printf("nudge: %.1f settings changed, by %.1f; shake: %.1f, by %.1f\n", sum_n[1] / 20.0, (double)sum_d[1] / sum_n[1],
           sum_n[2] / 20.0, (double)sum_d[2] / sum_n[2]);
    assert(sum_n[1] > 20 && sum_n[2] > sum_n[1] && sum_d[2] * sum_n[1] > sum_d[1] * sum_n[2]);

    /* trying a sound: its own name until a patch loads; edited, so Save offers the slot */
    patch_load(0); run(4);
    patch_try(v, "Random Lead"); run(6);
    assert(!strcmp(patch_working_name(), "Random Lead") && patch_edited());
    patch_load(0); run(4);
    assert(!patch_working_name()[0] && !patch_edited());
    printf("random_test passed\n");
    return 0;
}
