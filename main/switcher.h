/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/*
 * One board, two firmwares (synth step 36, player step 48): the synth and the media player both
 * live in the flash, and each can start the other in a few seconds, with no PC.
 *
 * The flash (partitions.csv, the same in both projects):
 *   synth     ota_0  the synth. First, so `idf.py flash` from the synth project goes here.
 *   player_a  ota_1  the player, and
 *   player_b  ota_2  its second slot for web updates ("previous version", rollback).
 * Settings (nvs) stay where they always were: the synth's ("synth") and the player's ("media")
 * survive, side by side.
 *
 * Switching sets the other's slot to boot and restarts. The firmware that starts confirms
 * itself, so rollback protection doesn't send it back.
 *
 * Call these from a task whose stack is in internal RAM (the LVGL task, app_main): they read and
 * check the flash.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "esp_partition.h"

#define SW_SLOT_SYNTH    "synth"           /* the partitions' names */
#define SW_SLOT_PLAYER_A "player_a"
#define SW_SLOT_PLAYER_B "player_b"

typedef enum { SW_SYNTH, SW_PLAYER } sw_role_t;

void sw_boot(sw_role_t me);                     /* early in app_main, after nvs_flash_init() */
bool sw_other_installed(char *version, size_t n);   /* the other firmware is there (and its version) */
esp_err_t sw_switch(void);                      /* start the other: doesn't return if it works */
const esp_partition_t *sw_player_update_slot(void);   /* player: where a web update goes (not the synth's) */
