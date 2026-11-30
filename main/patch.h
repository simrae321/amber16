/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/*
 * Patches (step 3): 32 slots, each a name and the engine's 24 settings.
 *
 * Slots 1-8 start with factory sounds; the rest start empty (loading one gives the starting
 * sound). Saving over any slot keeps it on the board (NVS, namespace "synth", keys p00..p31), and
 * the board starts on the patch last chosen ("cur"). The writing happens on a small task of its
 * own, so the screen never waits for the flash.
 *
 * Call these from the screen's task only (the keyboard's program changes are passed there).
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "engine.h"
#include "synth.h"

#define PATCH_SLOTS 64                      /* (32 until step 20) */
#define PATCH_NAME  16                       /* characters */

void patch_init(void);                       /* read them all (before the screen starts) */
void patch_start(void);                      /* load the patch last chosen (once the synth runs) */

int patch_current(void);                     /* 0..31 */
bool patch_used(int slot);                   /* has a sound (factory or saved) */
const char *patch_name(int slot);            /* "" if empty */
bool patch_factory(int slot);                /* still the factory sound */
bool patch_has_factory(int slot);            /* the slot came with a factory sound */

/* Backup (step 11): every saved patch to a text file, and back. A readable file, one [slot N]
 * section per patch, "name = ..." then "cutoff = 66" and so on (0-127). Restoring replaces the
 * slots the file has and leaves the others; settings missing from the file keep their defaults.
 * Both return how many patches, or -1, with a sentence for the screen in msg. */
void patch_volume_watch(void);
void patch_flush(void);                      /* save anything still waiting, now, and wait until it's written */

/* step 39: the keyboard guide's settings, kept with the others */
typedef struct { uint8_t chords, root, scale, follow; } patch_guide_t;   /* chords: names shown; follow: the Seq pattern's key */
void patch_guide(patch_guide_t *g);
void patch_set_guide(const patch_guide_t *g);
void patch_steps_watch(void);                /* the sequencer's patterns: saved once settled (step 16) */               /* the master volume: saved once it has settled (step 13) */
int patch_export(const char *path, char *msg, int cap);
int patch_import(const char *path, char *msg, int cap);

void patch_load(int slot);                   /* into the part being edited (step 17) */
void patch_save(int slot, const char *name); /* the sound as it is now, under that name */
bool patch_edited(void);                     /* changed since it was loaded or saved */
/* step 26: try a sound in the part being edited without saving it (a random one); it shows by its own
 * name until it's saved or another is loaded. Edited: still the slot's, so Save offers that slot. */
void patch_try(const uint8_t v[P_COUNT], const char *name);
const char *patch_working_name(void);        /* "" when it's the slot's own sound */

/* The two parts (step 17). patch_load, patch_save, patch_current and patch_edited work on the part
 * being edited (synth_edit_part); these name the part. */
int patch_current_part(int part);
void patch_load_part(int part, int slot);
bool patch_edited_part(int part);
void patch_parts_changed(void);              /* after synth_set_parts: remembered for the next start */

/* Performances (step 17): 8 of them, each the two parts' patches (by slot) with the mode, split
 * point, octaves and balance. Kept in NVS (f0..f7) and in the card backup. */
#define PERFS 8
#define PERF_NAME 35
bool perf_used(int i);
const char *perf_name(int i);                /* made from the patches' names when saved */
int perf_current(void);                      /* the one last recalled or saved, -1 none */
int perf_slot(int i, int part);
const synth_parts_t *perf_parts(int i);
void perf_save(int i);                       /* the parts as they are now */
void perf_recall(int i);
void perf_clear(int i);
void perf_auto_name(const synth_parts_t *p, int slot_a, int slot_b, char *out, int cap);
void patch_factory_restore(int slot);        /* back to the factory sound (or empty) */
