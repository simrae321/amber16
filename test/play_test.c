/* step 31: the playback core on a PC: header reading, the ring, mixing, and a round trip through the recorder's header */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include "play_core.h"
#include "rec_core.h"
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static void put32(uint8_t *p, uint32_t v) { p[0]=v; p[1]=v>>8; p[2]=v>>16; p[3]=v>>24; }
static void put16(uint8_t *p, uint16_t v) { p[0]=v; p[1]=v>>8; }
static size_t plain(uint8_t *h, int ch, int rate, int bits, int tag, uint32_t data, int extra_chunk)
{
    memset(h, 0, 200); memcpy(h, "RIFF", 4); memcpy(h + 8, "WAVE", 4);
    size_t at = 12;
    if (extra_chunk) { memcpy(h + at, "LIST", 4); put32(h + at + 4, 5); at += 8 + 6; }   /* odd size: padded */
    memcpy(h + at, "fmt ", 4); put32(h + at + 4, 16); put16(h + at + 8, tag); put16(h + at + 10, ch);
    put32(h + at + 12, rate); put32(h + at + 16, rate * ch * 2); put16(h + at + 20, ch * 2); put16(h + at + 22, bits);
    at += 24;
    memcpy(h + at, "data", 4); put32(h + at + 4, data); at += 8;
    return at;
}
int main(void)
{
    uint8_t h[600]; play_wav_t w; const char *why;
    /* our own recorder's header */
    rec_wav_header(h, 48000 * 4 * 3);
    why = play_wav_parse(h, 512, 512 + 48000 * 4 * 3, &w);
    CHECK(!why && w.channels == 2 && w.data_off == 512 && w.frames == 48000 * 3, "own header: %s off %u frames %u", why ? why : "-", w.data_off, w.frames);
    /* a recording cut short (sizes never written): to the end of the file */
    rec_wav_header(h, 0);
    why = play_wav_parse(h, 512, 512 + 48000 * 4 + 3, &w);
    CHECK(!why && w.frames == 48000, "unfinished: %u", w.frames);
    /* plain mono, with a LIST chunk before fmt */
    size_t off = plain(h, 1, 48000, 16, 1, 9600, 1);
    why = play_wav_parse(h, off, (uint32_t)off + 9600, &w);
    CHECK(!why && w.channels == 1 && w.data_off == off && w.frames == 4800, "mono: %s %u", why ? why : "-", w.frames);
    /* refusals */
    plain(h, 2, 44100, 16, 1, 100, 0); CHECK(play_wav_parse(h, 60, 200, &w) && strstr(play_wav_parse(h, 60, 200, &w), "48"), "44.1k refused");
    plain(h, 2, 48000, 24, 1, 100, 0); CHECK(play_wav_parse(h, 60, 200, &w) && strstr(play_wav_parse(h, 60, 200, &w), "16"), "24-bit refused");
    plain(h, 2, 48000, 16, 3, 100, 0); CHECK(play_wav_parse(h, 60, 200, &w) != NULL, "float refused");
    memcpy(h, "RIFX", 4); CHECK(play_wav_parse(h, 60, 200, &w) != NULL, "not RIFF");
    CHECK(play_wav_parse(h, 4, 4, &w) != NULL, "too short");
    /* the data size larger than the file */
    off = plain(h, 2, 48000, 16, 1, 0xFFFFFFFF, 0);
    why = play_wav_parse(h, off, (uint32_t)off + 4001, &w);
    CHECK(!why && w.frames == 1000, "oversize: %u", w.frames);

    /* the ring: put mono and stereo, mix with a level ramp */
    static int16_t buf[1024 * 2];
    play_ring_t g; play_ring_init(&g, buf, 1024);
    CHECK(play_ring_space(&g) == 1024 && play_ring_level(&g) == 0, "empty");
    int16_t mono[100]; for (int i = 0; i < 100; i++) mono[i] = 16384;
    play_ring_put(&g, mono, 100, 1);
    CHECK(play_ring_level(&g) == 100, "level %u", play_ring_level(&g));
    float l[64] = {0}, r[64] = {0};
    for (int i = 0; i < 64; i++) l[i] = r[i] = 0.1f;          /* the synth's sound already there */
    uint32_t got = play_ring_mix(&g, l, r, 64, 1.0f, 1.0f);
    CHECK(got == 64 && fabsf(l[10] - 0.6f) < 1e-4f && fabsf(r[63] - 0.6f) < 1e-4f, "mix adds: %f", l[10]);
    memset(l, 0, sizeof l); memset(r, 0, sizeof r);
    got = play_ring_mix(&g, l, r, 64, 0.0f, 1.0f);            /* only 36 left; ramp from 0 */
    CHECK(got == 36 && l[0] == 0.0f && l[35] > 0.25f && l[35] < 0.30f && l[40] == 0.0f, "short + ramp: %u %f %f", got, l[35], l[40]);
    /* wrap-around, stereo kept apart */
    play_ring_init(&g, buf, 1024);
    int16_t st[2 * 600];
    for (int round = 0; round < 5; round++) {
        for (int i = 0; i < 600; i++) { st[2 * i] = (int16_t)(i + round); st[2 * i + 1] = (int16_t)-(i + round); }
        CHECK(play_ring_space(&g) >= 600, "space");
        play_ring_put(&g, st, 600, 2);
        static float L[600], R[600]; memset(L, 0, sizeof L); memset(R, 0, sizeof R);
        got = play_ring_mix(&g, L, R, 600, 1, 1);
        int bad = 0;
        for (int i = 0; i < 600; i++) if (lrintf(L[i] * 32768) != i + round || lrintf(R[i] * 32768) != -(i + round)) bad++;
        CHECK(got == 600 && !bad, "round %d: %d bad", round, bad);
    }
    printf(fails ? "play_test: %d FAILED\n" : "play_test: all passed\n", fails);
    return fails != 0;
}
