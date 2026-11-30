/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/* Playing recordings back: see play.h. */
#include "play.h"
#include "play_core.h"
#include "rec.h"
#include "sd.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <strings.h>
#include <dirent.h>
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_heap_caps.h"

static const char *TAG = "play";

#define RING_FRAMES (128 * 1024)            /* 2.7 s at 48 kHz: 512 KB in PSRAM */
#define CHUNK_BYTES 8192                    /* a read: 16 sectors */

static play_ring_t s_ring;
static int16_t *s_ring_buf;                 /* PSRAM, kept once made */
static FILE *s_f;
static play_wav_t s_wav;
static char s_file[16];
static char s_err[64];
static TaskHandle_t s_task;
static volatile bool s_playing;             /* a file is open and its task running */
static volatile bool s_mixing;              /* the audio task takes from the ring */
static volatile bool s_halt;                /* the task should stop reading */
static volatile bool s_eof;                 /* the task has put the whole file in */
static volatile bool s_task_done;
static volatile bool s_ended;               /* the audio task has played the last of it (or faded out) */
static volatile uint32_t s_gap_frames;
static volatile int s_level = 100;
static float s_gain_now;                    /* the audio task's: where the level has got to */

/* ---- the audio task */
void play_mix(float *l, float *r, int n)
{
    if (!s_mixing) { s_gain_now = 0; return; }
    float want = s_halt ? 0.0f : s_level / 100.0f;
    float g0 = s_gain_now;
    uint32_t got = play_ring_mix(&s_ring, l, r, (uint32_t)n, g0, want);
    s_gain_now = want;
    if (s_halt) { s_mixing = false; s_ended = true; return; }   /* faded out across this block */
    if (got < (uint32_t)n) {
        if (s_eof) { s_mixing = false; s_ended = true; }        /* the end of the file */
        else s_gap_frames += (uint32_t)n - got;                 /* the card fell behind */
    }
}

/* ---- the card's task */
static void reader(void *arg)
{
    (void)arg;
    uint8_t *chunk = heap_caps_aligned_alloc(64, CHUNK_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    if (!chunk) snprintf(s_err, sizeof s_err, "No memory for the card's buffer");
    const uint32_t fb = 2u * s_wav.channels;                     /* bytes a frame, in the file */
    uint32_t left = s_wav.data_bytes;
    while (chunk && !s_halt && left) {
        uint32_t want = left < CHUNK_BYTES ? left : CHUNK_BYTES;
        want -= want % fb;
        uint32_t frames = want / fb;
        if (play_ring_space(&s_ring) < frames) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }
        size_t got = fread(chunk, 1, want, s_f);
        uint32_t gf = (uint32_t)got / fb;
        if (gf) play_ring_put(&s_ring, (const int16_t *)chunk, gf, s_wav.channels);
        left -= gf * fb;
        if (got < want) { if (left) snprintf(s_err, sizeof s_err, "The card was taken out"); break; }
    }
    s_eof = true;
    heap_caps_free(chunk);
    s_task_done = true;
    s_task = NULL;
    vTaskDelete(NULL);
}

static void finish(void)                    /* the screen's task, once the reader and the mixing have stopped */
{
    if (s_f) { fclose(s_f); s_f = NULL; }
    sd_unmount();
    s_playing = false;
}

/* ---- the screen's task */
static bool is_wav(const char *n)
{
    size_t k = strlen(n);
    return k > 4 && k < 16 && !strcasecmp(n + k - 4, ".WAV");
}
static int newest_first(const void *a, const void *b) { return strcasecmp(((const play_file_t *)b)->name, ((const play_file_t *)a)->name); }

static const char *open_wav(const char *path, FILE **fp, play_wav_t *w)
{
    struct stat st;
    if (stat(path, &st) != 0) return "It's gone from the card";
    FILE *f = fopen(path, "rb");
    if (!f) return "It couldn't be opened";
    uint8_t *h = heap_caps_malloc(4096, MALLOC_CAP_SPIRAM);   /* (PSRAM: internal memory is scarce) */
    if (!h) { fclose(f); return "No memory to read it"; }
    size_t n = fread(h, 1, 4096, f);
    const char *why = play_wav_parse(h, n, (uint32_t)st.st_size, w);
    heap_caps_free(h);
    if (why || !fp) fclose(f);
    else *fp = f;
    return why;
}

int play_list(play_file_t *out, int max, char *msg, int cap)
{
    if (!sd_mount(msg, cap)) return -1;
    DIR *d = opendir(SD_DIR);
    if (!d) { snprintf(msg, (size_t)cap, "No synth folder on the card yet"); sd_unmount(); return 0; }
    const char *busy = rec_current_file();  /* the one being recorded isn't finished yet */
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < max) {
        if (!is_wav(e->d_name) || (busy && !strcasecmp(busy, e->d_name))) continue;
        snprintf(out[n].name, sizeof out[n].name, "%s", e->d_name);
        n++;
    }
    closedir(d);
    qsort(out, (size_t)n, sizeof *out, newest_first);
    for (int i = 0; i < n; i++) {
        char path[48];
        snprintf(path, sizeof path, SD_DIR "/%s", out[i].name);
        play_wav_t w;
        out[i].playable = open_wav(path, NULL, &w) == NULL;
        out[i].seconds = out[i].playable ? w.frames / PLAY_RATE : 0;
    }
    sd_unmount();
    msg[0] = 0;
    return n;
}

bool play_start(const char *name, char *msg, int cap)
{
    play_stop_wait();                           /* let the last one wind down (a block or two) */
    if (s_playing) { snprintf(msg, (size_t)cap, "Still stopping the last one"); return false; }
    if (!s_ring_buf) {
        s_ring_buf = heap_caps_malloc(RING_FRAMES * 4, MALLOC_CAP_SPIRAM);
        if (!s_ring_buf) { snprintf(msg, (size_t)cap, "No memory for playing"); return false; }
    }
    if (!sd_mount(msg, cap)) return false;
    char path[48];
    snprintf(path, sizeof path, SD_DIR "/%s", name);
    const char *why = open_wav(path, &s_f, &s_wav);
    if (why) { snprintf(msg, (size_t)cap, "%s: %s", name, why); sd_unmount(); return false; }
    fseek(s_f, (long)s_wav.data_off, SEEK_SET);
    setvbuf(s_f, NULL, _IONBF, 0);
    snprintf(s_file, sizeof s_file, "%s", name);
    play_ring_init(&s_ring, s_ring_buf, RING_FRAMES);
    s_err[0] = 0;
    s_gap_frames = 0;
    s_halt = s_eof = s_task_done = s_ended = false;
    s_playing = true;
    if (xTaskCreatePinnedToCore(reader, "play", 4096, NULL, 3, &s_task, 0) != pdPASS) {
        snprintf(msg, (size_t)cap, "No memory to play");
        fclose(s_f); s_f = NULL; sd_unmount(); s_playing = false; return false;
    }
    /* a moment's head start, so it doesn't begin with a gap */
    for (int i = 0; i < 25 && play_ring_level(&s_ring) < PLAY_RATE / 4 && !s_eof; i++) vTaskDelay(pdMS_TO_TICKS(10));
    s_mixing = true;
    ESP_LOGI(TAG, "playing %s (%u s)", s_file, (unsigned)(s_wav.frames / PLAY_RATE));
    snprintf(msg, (size_t)cap, "Playing %s", s_file);
    return true;
}

void play_stop(void)
{
    if (!s_playing) return;
    s_halt = true;                          /* the reader stops; the audio task fades out over a block */
    if (!s_mixing) s_ended = true;
}

bool play_poll(play_status_t *st, char *msg, int cap)
{
    bool done = false;
    if (s_playing && s_ended && s_task_done) {
        unsigned gaps = s_gap_frames * 1000u / PLAY_RATE;
        if (s_err[0]) snprintf(msg, (size_t)cap, "%s: %s", s_file, s_err);
        else if (s_halt) snprintf(msg, (size_t)cap, "Stopped %s", s_file);
        else if (gaps) snprintf(msg, (size_t)cap, "Played %s (%u ms lost: a slow card)", s_file, gaps);
        else snprintf(msg, (size_t)cap, "Played %s", s_file);
        finish();
        done = true;
    }
    play_status(st);
    return done;
}

void play_status(play_status_t *st)
{
    st->playing = s_playing;
    uint32_t pos = s_ring.r;
    if (pos > s_wav.frames) pos = s_wav.frames;
    st->pos_s = s_playing ? pos / PLAY_RATE : 0;
    st->len_s = s_wav.frames / PLAY_RATE;
    snprintf(st->file, sizeof st->file, "%s", s_file);
    st->gaps_ms = s_gap_frames * 1000u / PLAY_RATE;
}

void play_stop_wait(void)
{
    play_stop();
    for (int i = 0; i < 50 && s_playing; i++) {
        play_status_t st; char m[8];
        if (!play_poll(&st, m, sizeof m) && s_playing) vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void play_set_level(int percent) { s_level = percent < 0 ? 0 : percent > 100 ? 100 : percent; }
int play_level(void) { return s_level; }

bool play_delete(const char *name, char *msg, int cap)
{
    if (s_playing && !strcasecmp(name, s_file)) { snprintf(msg, (size_t)cap, "Stop it first"); return false; }
    const char *busy = rec_current_file();
    if (busy && !strcasecmp(busy, name)) { snprintf(msg, (size_t)cap, "It's still being recorded"); return false; }
    if (!sd_mount(msg, cap)) return false;
    char path[48];
    snprintf(path, sizeof path, SD_DIR "/%s", name);
    bool ok = remove(path) == 0;
    sd_unmount();
    snprintf(msg, (size_t)cap, ok ? "Deleted %s" : "Couldn't delete %s", name);
    ESP_LOGI(TAG, "%s", msg);
    return ok;
}
