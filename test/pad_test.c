/* step 25: the XY pad as two sources in the mod matrix */
#include <stdio.h>
#include <math.h>
#include <string.h>
#include <assert.h>
#include <unistd.h>
#include <sys/wait.h>
#include "synth.h"
#include "engine.h"
#include "patch.h"

#define SR 48000
static float L[64], R[64];
static void msg(int s, int a, int b) { midi_msg_t m = { 0, (uint8_t)s, (uint8_t)a, (uint8_t)b }; synth_midi(&m); }
static void run(int blocks) { for (int i = 0; i < blocks; i++) synth_render(L, R, NULL, 64); }

/* how bright: the share of the sound's energy in its changes from sample to sample */
static float brightness(int blocks)
{
    double e = 0, d = 0; float prev = 0;
    for (int b = 0; b < blocks; b++) {
        synth_render(L, R, NULL, 64);
        for (int i = 0; i < 64; i++) { e += (double)L[i] * L[i]; d += (double)(L[i] - prev) * (L[i] - prev); prev = L[i]; }
    }
    return e > 0 ? (float)(d / e) : 0.0f;
}

static void render(float *out, int blocks)
{
    for (int b = 0; b < blocks; b++) { synth_render(L, R, NULL, 64); memcpy(out + b * 64, L, sizeof L); }
}

int main(void)
{
    synth_init(SR);
    patch_init();
    patch_start();
    assert(!strcmp(engine_mod_src_name(MS_PAD_X), "Pad X") && !strcmp(engine_mod_src_name(MS_PAD_Y), "Pad Y"));
    assert(MS_FIXED == 11 && MS_PAD_X == 12);                  /* added at the end: saved patches keep their routes */

    patch_load(35);                                            /* Pad Sweep: X cutoff, Y resonance */
    run(8);
    assert(!strcmp(patch_name(35), "Pad Sweep"));
    msg(0x90, 48, 100);
    run(SR / 2 / 64);
    float b[3];
    const float xs[3] = { -1.0f, 0.0f, 1.0f };
    for (int k = 0; k < 3; k++) {
        synth_set_pad(xs[k], 0.0f);
        run(40);                                               /* glide there (~15 ms) */
        b[k] = brightness(200);
        printf("pad x %+.0f: brightness %.4f\n", (double)xs[k], (double)b[k]);
    }
    assert(b[0] < b[1] * 0.7f && b[2] > b[1] * 1.4f);           /* left darker, right brighter */
    msg(0x80, 48, 0);
    msg(0xB0, 123, 0);
    run(SR / 64);

    /* in the centre the pad changes nothing: Pad Sweep sounds exactly as with its pad routes removed
     * (each rendered in a fresh process: the effects keep their tails across synth_init) */
    static float a[400 * 64], c[400 * 64];
    for (int k = 0; k < 2; k++) {
        int fd[2];
        assert(pipe(fd) == 0);
        pid_t pid = fork();
        if (pid == 0) {
            close(fd[0]);
            synth_init(SR); patch_init(); patch_start();
            patch_load(35); run(2);
            if (k) { synth_set_param(P_MOD1_SRC, MS_OFF); synth_set_param(P_MOD2_SRC, MS_OFF); }
            run(6);
            msg(0x90, 52, 100); render(a, 400);
            ssize_t w = write(fd[1], a, sizeof a); (void)w;
            _exit(0);
        }
        close(fd[1]);
        float *dst = k ? c : a;
        size_t got = 0;
        while (got < sizeof a) { ssize_t r = read(fd[0], (char *)dst + got, sizeof a - got); if (r <= 0) break; got += (size_t)r; }
        close(fd[0]);
        waitpid(pid, NULL, 0);
        assert(got == sizeof a);
    }
    assert(!memcmp(a, c, sizeof a));
    printf("centre: identical to no pad routes\n");

    /* it glides, never jumps */
    synth_init(SR); patch_init(); patch_start(); patch_load(35); run(8);
    msg(0x90, 48, 100); run(100);
    float prev = 0, worst = 0;
    synth_set_pad(1.0f, 1.0f);
    for (int bl = 0; bl < 50; bl++) {
        synth_render(L, R, NULL, 64);
        for (int i = 0; i < 64; i++) { float j = fabsf(L[i] - prev); if (bl && j > worst) worst = j; prev = L[i]; }
    }
    printf("largest step while it moves: %.3f\n", (double)worst);
    assert(worst < 0.5f);
    float px, py; synth_pad(&px, &py);
    assert(px == 1.0f && py == 1.0f);
    printf("pad_test passed\n");
    return 0;
}
