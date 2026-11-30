/* step 24: each part has its own chorus and delay; the reverb is shared, its time and tone Part A's */
#include <stdio.h>
#include <math.h>
#include <string.h>
#include <assert.h>
#include "synth.h"
#include "engine.h"
#include "patch.h"
#include "fx.h"

#define SR 48000
static float L[64], R[64];
static void msg(int s, int a, int b) { midi_msg_t m = { 0, (uint8_t)s, (uint8_t)a, (uint8_t)b }; synth_midi(&m); }
static void run(int blocks) { for (int i = 0; i < blocks; i++) synth_render(L, R, NULL, 64); }

static void set(int part, int p, int v) { synth_set_edit_part(part); synth_set_param(p, v); run(1); }

/* a short click through each part, no reverb, no chorus, one echo */
static void prepare(int part, int dly_time, int dly_level)
{
    set(part, P_AMP_A, 0); set(part, P_AMP_D, 10); set(part, P_AMP_S, 0); set(part, P_AMP_R, 5);
    set(part, P_CHORUS, 0); set(part, P_REV_LEVEL, 0); set(part, P_DLY_FB, 0);
    set(part, P_DLY_TIME, dly_time); set(part, P_DLY_LEVEL, dly_level);
    set(part, P_LFO_FILTER, 0); set(part, P_VIB_DEPTH, 0);
}

/* where the loudest moment after the first 60 ms comes, in ms */
static int echo_ms(int note, float *peak_out)
{
    static float buf[SR * 2];
    run(SR / 64);                                       /* let everything settle */
    msg(0x90, note, 110);
    int n = 0;
    for (int b = 0; b < (SR * 2) / 64; b++) {
        synth_render(L, R, NULL, 64);
        for (int i = 0; i < 64; i++) buf[n++] = fabsf(L[i]) + fabsf(R[i]);
        if (b == 2) msg(0x80, note, 0);
    }
    int best = 0; float peak = 0;
    for (int i = SR * 60 / 1000; i < n; i++) if (buf[i] > peak) { peak = buf[i]; best = i; }
    if (peak_out) *peak_out = peak;
    return best * 1000 / SR;
}

int main(void)
{
    synth_init(SR);
    patch_init();
    patch_start();
    assert(fx_own(0) && fx_own(1));
    synth_parts_t sp = { PARTS_SPLIT, 60, { 0, 0 }, 0, { 0, 0 } };
    synth_set_parts(&sp);
    patch_load_part(0, 0); patch_load_part(1, 0); run(4);

    prepare(0, 115, 0);                                 /* A: a long delay time, but no send */
    prepare(1, 68, 127);                                /* B: a short echo, fully sent */
    char t[32];
    synth_set_edit_part(1); engine_param_text(P_DLY_TIME, t, sizeof t);
    printf("Part B's delay time: %s\n", t);

    float pk;
    int ms = echo_ms(48, &pk);                          /* below the split: Part B */
    printf("Part B's echo at %d ms (peak %.3f)\n", ms, (double)pk);
    fflush(stdout); assert(pk > 0.01f && ms > 150 && ms < 260);         /* its own time (before step 24: Part A's ~1 s) */
    ms = echo_ms(72, &pk);                              /* Part A: no delay send, so no echo */
    printf("Part A's loudest after 60 ms: %.5f\n", (double)pk);
    assert(pk < 0.01f);

    /* the reverb is shared: on Part B, its time and tone are Part A's */
    int a_time = engine_param_value_part(0, P_REV_TIME), b_time = engine_param_value_part(1, P_REV_TIME);
    synth_set_edit_part(1);
    assert(engine_param_value(P_REV_TIME) == a_time);
    synth_set_param(P_REV_TIME, a_time == 20 ? 30 : 20); run(1);
    assert(engine_param_value_part(0, P_REV_TIME) == (a_time == 20 ? 30 : 20));   /* Part A's changed */
    assert(engine_param_value_part(1, P_REV_TIME) == b_time);                      /* Part B's own: as loaded */
    assert(engine_param_shared(P_REV_TONE) && !engine_param_shared(P_REV_LEVEL) && !engine_param_shared(P_DLY_TIME));
    synth_set_param(P_DLY_TIME, 40); run(1);            /* the delay time is Part B's own */
    assert(engine_param_value_part(1, P_DLY_TIME) == 40 && engine_param_value_part(0, P_DLY_TIME) == 115);
    printf("fx2_test passed\n");
    return 0;
}
