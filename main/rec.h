/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/*
 * Recording to the microSD card (step 27): what you hear (after the effects, in stereo) as a WAV
 * file, 48 kHz 16-bit, in /synth on the card: REC0001.WAV, REC0002.WAV ...
 *
 * The audio task only copies each block into a 4-second ring in PSRAM (rec_feed). A task on the
 * other core, there only while recording, writes it to the card in whole sectors through a small
 * internal buffer. Nothing waits on the card: if it stalls for longer than the ring holds, the gap
 * is counted and reported.
 *
 * rec_start, rec_stop, rec_poll: the screen's task (which also mounts and unmounts the card).
 */
#pragma once
#include <stdbool.h>

typedef enum { REC_OFF, REC_ON, REC_FINISHING } rec_state_t;

typedef struct {
    rec_state_t state;
    unsigned seconds;                   /* recorded so far (or in the last file) */
    char file[16];                      /* "REC0007.WAV" */
    unsigned dropped_ms;                /* lost to a stalled card */
} rec_status_t;

bool rec_start(char *msg, int cap);     /* false: msg says why (no card, full ...) */
void rec_stop(void);                    /* finishes in the background */
void rec_feed(const float *l, const float *r, int n);   /* the audio task: every block */
/* the screen's task, now and then: the state; when a file has just been finished, msg says how it
 * went (and the card is let go). True once, as it finishes. */
bool rec_poll(rec_status_t *st, char *msg, int cap);
/* step 31: the file being written now ("REC0007.WAV"), or NULL: playback leaves it alone */
const char *rec_current_file(void);
