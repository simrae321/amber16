/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/*
 * One board, two firmwares: the synth and the media player, switched between without the PC.
 * The same file is in both projects (synth step 36, player step 48). See switcher.h.
 */
#include "switcher.h"
#include <string.h>
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "nvs.h"

static const char *TAG = "switcher";
static sw_role_t s_me;

#define NS        "switch"         /* NVS: "player" the player's slot last run, "go" set while switching */
/* The projects' names, in their app descriptions: "|" separates the accepted names (the newer
 * published names first, then the older ones, so firmware built under either is recognised). */
#define SYNTH_APP  "amber16|synth"
#define PLAYER_APP "music_only|lvgl_demo_v9"

static const esp_partition_t *app_part(const char *label)
{
    return esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, label);
}

/* name is one of the "|"-separated names in list */
static bool name_in(const char *name, const char *list)
{
    size_t n = strnlen(name, sizeof(((esp_app_desc_t *)0)->project_name));
    for (const char *a = list; *a; ) {
        const char *e = strchr(a, '|');
        size_t k = e ? (size_t)(e - a) : strlen(a);
        if (k == n && !strncmp(name, a, k)) return true;
        if (!e) break;
        a = e + 1;
    }
    return false;
}

/* p holds a firmware called app (by its description: the image itself is checked when switching) */
static bool holds(const esp_partition_t *p, const char *app, esp_app_desc_t *d)
{
    esp_app_desc_t dd;
    if (!d) d = &dd;
    if (!p || esp_ota_get_partition_description(p, d) != ESP_OK) return false;
    if (!name_in(d->project_name, app)) return false;
    esp_ota_img_states_t st;
    if (esp_ota_get_state_partition(p, &st) == ESP_OK && (st == ESP_OTA_IMG_INVALID || st == ESP_OTA_IMG_ABORTED))
        return false;                              /* rolled back from: not to be started */
    return true;
}

/* the player's slot to start: the one it last ran from, else whichever holds it */
static const esp_partition_t *player_slot(esp_app_desc_t *d)
{
    char last[17] = "";
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        size_t n = sizeof(last);
        if (nvs_get_str(h, "player", last, &n) != ESP_OK) last[0] = 0;
        nvs_close(h);
    }
    if (last[0] && holds(app_part(last), PLAYER_APP, d)) return app_part(last);
    if (holds(app_part(SW_SLOT_PLAYER_A), PLAYER_APP, d)) return app_part(SW_SLOT_PLAYER_A);
    if (holds(app_part(SW_SLOT_PLAYER_B), PLAYER_APP, d)) return app_part(SW_SLOT_PLAYER_B);
    return NULL;
}

static const esp_partition_t *other(esp_app_desc_t *d)
{
    if (s_me == SW_PLAYER) return holds(app_part(SW_SLOT_SYNTH), SYNTH_APP, d) ? app_part(SW_SLOT_SYNTH) : NULL;
    return player_slot(d);
}

void sw_boot(sw_role_t me)
{
    s_me = me;
    const esp_partition_t *run = esp_ota_get_running_partition();
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;
    uint8_t go = 0;
    nvs_get_u8(h, "go", &go);
    if (go) nvs_erase_key(h, "go");
    if (me == SW_PLAYER && run && !strncmp(run->label, "player", 6)) {
        char last[17] = "";
        size_t n = sizeof(last);
        if (nvs_get_str(h, "player", last, &n) != ESP_OK || strcmp(last, run->label))
            nvs_set_str(h, "player", run->label);  /* so the synth starts this one */
    }
    nvs_commit(h);
    nvs_close(h);
    /* Started by a switch (or the synth, which never has a trial): we're the right firmware, so no
     * rollback. A player started by its own web update keeps its trial (webui.c). */
    esp_ota_img_states_t st;
    if (run && esp_ota_get_state_partition(run, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY &&
        (go || me == SW_SYNTH)) {
        esp_ota_mark_app_valid_cancel_rollback();
        ESP_LOGI(TAG, "started by a switch: kept");
    }
    ESP_LOGI(TAG, "%s, running from %s", me == SW_SYNTH ? "synth" : "player", run ? run->label : "?");
}

bool sw_other_installed(char *version, size_t n)
{
    esp_app_desc_t d;
    if (!other(&d)) return false;
    if (version && n) {
        strncpy(version, d.version, n - 1);
        version[n - 1] = 0;
    }
    return true;
}

esp_err_t sw_switch(void)
{
    const esp_partition_t *to = other(NULL);
    if (!to) return ESP_ERR_NOT_FOUND;
    esp_err_t e = esp_ota_set_boot_partition(to);   /* checks the whole image first */
    if (e != ESP_OK && s_me == SW_SYNTH) {          /* the player's other slot, if that one's sound */
        ESP_LOGE(TAG, "can't start %s: %s", to->label, esp_err_to_name(e));
        const esp_partition_t *alt = app_part(strcmp(to->label, SW_SLOT_PLAYER_A) ? SW_SLOT_PLAYER_A : SW_SLOT_PLAYER_B);
        if (holds(alt, PLAYER_APP, NULL)) { to = alt; e = esp_ota_set_boot_partition(to); }
    }
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "can't start %s: %s", to->label, esp_err_to_name(e));
        return e;
    }
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "go", 1);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGW(TAG, "switching to the %s (%s)", s_me == SW_SYNTH ? "player" : "synth", to->label);
    esp_restart();
    return ESP_OK;
}

const esp_partition_t *sw_player_update_slot(void)
{
    const esp_partition_t *run = esp_ota_get_running_partition();
    const esp_partition_t *a = app_part(SW_SLOT_PLAYER_A), *b = app_part(SW_SLOT_PLAYER_B);
    if (!a || !b) return esp_ota_get_next_update_partition(NULL);   /* the old two-slot table */
    return run == a ? b : a;
}
