/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/*
 * Playing recordings back from the microSD card (step 31): the WAVs in /synth (the recorder's
 * REC0001.WAV ... and any other 48 kHz 16-bit WAV put there).
 *
 * A task on core 0, there only while one plays, reads the file through a small internal buffer
 * into a 2.7-second ring in PSRAM. The audio task adds it to the synth's output (play_mix), after
 * the effects and the master volume, at its own level. The synth stays playable on top; and since
 * it's added before the recorder takes its copy, recording while one plays records both.
 *
 * Everything but play_mix: the screen's task (which also mounts and unmounts the card).
 */
#pragma once
#include <stdbool.h>

#define PLAY_MAX_FILES 64

typedef struct {
    char name[16];                      /* "REC0007.WAV" (8.3) */
    unsigned seconds;                   /* its length; 0 if it won't play */
    bool playable;
} play_file_t;

typedef struct {
    bool playing;
    unsigned pos_s, len_s;              /* where it's got to, and its length */
    char file[16];
    unsigned gaps_ms;                   /* lost to a slow card */
} play_status_t;

/* the files, newest (highest number) first; -1 and msg if the card can't be read */
int play_list(play_file_t *out, int max, char *msg, int cap);
bool play_start(const char *name, char *msg, int cap);     /* from the start; stops any other first */
void play_stop(void);
/* the screen's task, now and then; true once when a file has ended (or failed: msg says why) */
bool play_poll(play_status_t *st, char *msg, int cap);
void play_status(play_status_t *st);    /* the same, without finishing anything off */
void play_stop_wait(void);              /* stop, and wait (a moment) until the file is let go */
void play_set_level(int percent);       /* 0-100: 100 is as recorded */
int play_level(void);
bool play_delete(const char *name, char *msg, int cap);    /* not while it plays or is being recorded */

void play_mix(float *l, float *r, int n);                  /* the audio task: every block */
