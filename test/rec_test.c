/* step 27: recording's ring and WAV header */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <assert.h>
#include <pthread.h>
#include "rec_core.h"

static int16_t buf[1024 * 2];
static rec_ring_t g;
static int16_t got[200000 * 2];
static volatile int done;

static void *producer(void *a)
{
    (void)a;
    float l[32], r[32];
    for (int b = 0; b < 200000 / 32; b++) {
        for (int i = 0; i < 32; i++) { int n = b * 32 + i; l[i] = (float)(n % 30000) / 32767.0f; r[i] = -l[i]; }
        while (rec_ring_level(&g) > 1024 - 32) ;          /* (the real one drops instead; here: no gaps) */
        rec_ring_put(&g, l, r, 32);
    }
    done = 1;
    return NULL;
}

int main(void)
{
    /* the header: a 512-byte WAV that ordinary readers accept */
    uint8_t h[REC_HEADER];
    rec_wav_header(h, 4000);
    assert(!memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WAVEfmt ", 8) && !memcmp(h + 36, "JUNK", 4) && !memcmp(h + 504, "data", 4));
    uint32_t riff = h[4] | h[5] << 8 | h[6] << 16 | (uint32_t)h[7] << 24, junk = h[40] | h[41] << 8, data = h[508] | h[509] << 8;
    assert(riff == 512 - 8 + 4000 && 36 + 8 + junk == 504 && data == 4000);
    FILE *f = fopen("/tmp/rec_test.wav", "wb");
    fwrite(h, 1, sizeof h, f);
    for (int i = 0; i < 1000; i++) { int16_t s[2] = { (int16_t)(10000 * sin(i * 0.1)), 0 }; fwrite(s, 2, 2, f); }
    fclose(f);

    /* the ring across two threads: everything arrives, in order */
    rec_ring_init(&g, buf, 1024);
    pthread_t t;
    pthread_create(&t, NULL, producer, NULL);
    long n = 0;
    while (!done || rec_ring_level(&g)) n += rec_ring_get(&g, got + n * 2, 300);
    pthread_join(t, NULL);
    assert(n == 200000 / 32 * 32);
    for (long i = 0; i < n; i++) {
        int16_t want = (int16_t)lrintf((float)(i % 30000) / 32767.0f * 32767.0f);
        assert(got[i * 2] == want && got[i * 2 + 1] == -want);
    }
    assert(g.dropped == 0);

    /* full: the block is dropped and counted, never half-written */
    rec_ring_init(&g, buf, 1024);
    float l[600] = { 0 }, r[600] = { 0 };
    rec_ring_put(&g, l, r, 600);
    rec_ring_put(&g, l, r, 600);
    assert(rec_ring_level(&g) == 600 && g.dropped == 600);
    printf("rec_test passed (%ld frames through the ring)\n", n);
    return 0;
}
