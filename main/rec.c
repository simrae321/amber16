/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/* Recording to the card: see rec.h. */
#include "rec.h"
#include "rec_core.h"
#include "sd.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_heap_caps.h"

static const char *TAG = "rec";

#define RING_FRAMES (256 * 1024)            /* 5.5 s at 48 kHz: 1 MB in PSRAM */
#define CHUNK_FRAMES 2048                   /* 8 KB a write: 16 sectors */
#define MAX_BYTES (0xFFFFFFFFu - REC_HEADER - 1024 * 1024)   /* a WAV's limit (about 6 hours) */

static rec_ring_t s_ring;
static int16_t *s_ring_buf;                 /* PSRAM, kept once made */
static volatile rec_state_t s_state;
static volatile bool s_stop;
static volatile bool s_feeding;             /* the audio task may put blocks in */
static volatile bool s_finished;            /* the card's task is done: rec_poll tidies up */
static FILE *s_f;
static uint32_t s_bytes;
static char s_file[16];
static char s_err[64];
static TaskHandle_t s_task;

void rec_feed(const float *l, const float *r, int n)
{
    if (s_feeding) rec_ring_put(&s_ring, l, r, n);
}

static void writer(void *arg)
{
    (void)arg;
    int16_t *chunk = heap_caps_aligned_alloc(64, CHUNK_FRAMES * 4, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    if (!chunk) snprintf(s_err, sizeof s_err, "No memory for the card's buffer");
    while (chunk && !s_err[0]) {
        bool stopping = s_stop;
        uint32_t level = rec_ring_level(&s_ring);
        if (level < CHUNK_FRAMES && !stopping) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }
        if (!level && stopping) break;
        uint32_t n = rec_ring_get(&s_ring, chunk, CHUNK_FRAMES);   /* (at the end, what's left) */
        if (fwrite(chunk, 4, n, s_f) != n) { snprintf(s_err, sizeof s_err, "The card is full, or was taken out"); break; }
        s_bytes += n * 4;
        if (s_bytes >= MAX_BYTES) { snprintf(s_err, sizeof s_err, "Stopped at the WAV file's size limit"); break; }
    }
    s_feeding = false;
    /* the header, with the sizes now known */
    uint8_t h[REC_HEADER];
    rec_wav_header(h, s_bytes);
    if (!(fseek(s_f, 0, SEEK_SET) == 0 && fwrite(h, 1, REC_HEADER, s_f) == REC_HEADER) && !s_err[0])
        snprintf(s_err, sizeof s_err, "Couldn't finish the file");
    if (fclose(s_f) != 0 && !s_err[0]) snprintf(s_err, sizeof s_err, "Couldn't finish the file");
    s_f = NULL;
    heap_caps_free(chunk);
    s_finished = true;
    s_task = NULL;
    vTaskDelete(NULL);
}

bool rec_start(char *msg, int cap)
{
    if (s_state != REC_OFF) { snprintf(msg, (size_t)cap, "Already recording"); return false; }
    if (!s_ring_buf) {
        s_ring_buf = heap_caps_malloc(RING_FRAMES * 4, MALLOC_CAP_SPIRAM);
        if (!s_ring_buf) { snprintf(msg, (size_t)cap, "No memory for recording"); return false; }
    }
    if (!sd_mount(msg, cap)) return false;
    int n = 1;                                  /* the next number not used */
    for (; n < 10000; n++) {
        snprintf(s_file, sizeof s_file, "REC%04d.WAV", n);
        char path[48];
        snprintf(path, sizeof path, SD_DIR "/%s", s_file);
        struct stat st;
        if (stat(path, &st) != 0) break;
    }
    char path[48];
    snprintf(path, sizeof path, SD_DIR "/%s", s_file);
    s_f = n < 10000 ? fopen(path, "wb") : NULL;
    if (!s_f) { snprintf(msg, (size_t)cap, "Couldn't make a file on the card"); sd_unmount(); return false; }
    setvbuf(s_f, NULL, _IONBF, 0);             /* straight through: our chunks are whole sectors already */
    uint8_t h[REC_HEADER];
    rec_wav_header(h, 0);                       /* sizes filled in at the end */
    if (fwrite(h, 1, REC_HEADER, s_f) != REC_HEADER) {
        snprintf(msg, (size_t)cap, "Couldn't write to the card");
        fclose(s_f); s_f = NULL; sd_unmount(); return false;
    }
    rec_ring_init(&s_ring, s_ring_buf, RING_FRAMES);
    s_bytes = 0;
    s_err[0] = 0;
    s_stop = false;
    s_finished = false;
    /* core 0, below the screen: the card can take its time */
    if (xTaskCreatePinnedToCore(writer, "rec", 5120, NULL, 3, &s_task, 0) != pdPASS) {
        snprintf(msg, (size_t)cap, "No memory to record");
        fclose(s_f); s_f = NULL; remove(path); sd_unmount(); return false;
    }
    s_state = REC_ON;
    s_feeding = true;
    ESP_LOGI(TAG, "recording to %s", s_file);
    snprintf(msg, (size_t)cap, "Recording to %s", s_file);
    return true;
}

const char *rec_current_file(void) { return s_state != REC_OFF ? s_file : NULL; }

void rec_stop(void)
{
    if (s_state != REC_ON) return;
    s_feeding = false;                          /* nothing more in; the rest goes to the card */
    s_stop = true;
    s_state = REC_FINISHING;
}

bool rec_poll(rec_status_t *st, char *msg, int cap)
{
    bool done = false;
    if (s_state != REC_OFF && s_finished) {     /* the card's task has finished the file */
        s_finished = false;
        s_state = REC_OFF;
        sd_unmount();
        unsigned secs = s_bytes / (REC_RATE * 4);
        unsigned gaps = s_ring.dropped * 1000u / REC_RATE;
        if (s_err[0]) snprintf(msg, (size_t)cap, "%s: %s kept, %u:%02u", s_err, s_file, secs / 60, secs % 60);
        else if (gaps) snprintf(msg, (size_t)cap, "Saved %s, %u:%02u (%u ms lost: a slow card)", s_file, secs / 60, secs % 60, gaps);
        else snprintf(msg, (size_t)cap, "Saved %s, %u:%02u", s_file, secs / 60, secs % 60);
        ESP_LOGI(TAG, "%s", msg);
        done = true;
    }
    st->state = s_state;
    st->seconds = (s_bytes + rec_ring_level(&s_ring) * 4) / (REC_RATE * 4);
    snprintf(st->file, sizeof st->file, "%s", s_file);
    st->dropped_ms = s_ring.dropped * 1000u / REC_RATE;
    return done;
}
