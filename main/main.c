/*
 * SPDX-FileCopyrightText: 2026 S. Rae
 * SPDX-License-Identifier: Apache-2.0
 */
/*
 * Amber 16: an analogue-style synthesiser on the ESP32-P4 7" board.
 *
 *   USB MIDI keyboard ──> usb_midi ──┬──> synth (test voice) ──> audio_out (ES8311, ~4 ms)
 *                                    └──> ui (what the keyboard sends, on the screen)
 */
#include "esp_log.h"
#include "esp_app_desc.h"
#include "board.h"
#include "usb_core.h"
#include "usb_midi.h"
#include "synth.h"
#include "audio_out.h"
#include "ui.h"
#include "patch.h"
#include "switcher.h"
#include "nvs_flash.h"
#include "esp_heap_caps.h"

static const char *TAG = "synth";

/* internal RAM left, for the log (step 26b: the screen, the sound, USB and the effects share it) */
static void ram_note(const char *when)
{
    ESP_LOGI(TAG, "internal RAM %s: %u KB free, largest DMA block %u KB", when,
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL) / 1024));
}

static void on_midi(const midi_msg_t *m, void *arg)
{
    (void)arg;
    synth_midi(m);              /* first, so the sound is never held up by the screen */
    ui_midi(m);
}

void app_main(void)
{
    ESP_LOGI(TAG, "Amber 16 %s - Copyright 2026 S. Rae - Apache License 2.0", esp_app_get_description()->version);

    esp_err_t e = nvs_flash_init();             /* the patches are kept here (step 3) */
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "the settings store needed clearing: patches start from the factory set");
        nvs_flash_erase();
        nvs_flash_init();
    }
    sw_boot(SW_SYNTH);                          /* step 36: started from the player? stay (switcher.h) */
    /* step 26b: internal RAM is tight, so the fixed, must-have users take theirs first: the USB host,
     * then the screen's draw buffers. The effects come after and take what's left (keeping a reserve
     * for I2S and the keyboard's transfers); what doesn't fit goes to PSRAM. */
    ram_note("at start");
    esp_err_t usb = usb_core_start();
    if (usb != ESP_OK) ESP_LOGE(TAG, "the USB port didn't start");
    lv_display_t *disp = board_display_start();
    if (!disp) ESP_LOGE(TAG, "the screen didn't start");
    ram_note("after USB and the screen");

    synth_init(AUDIO_RATE);
    patch_init();
    if (disp) {
        ui_start();
        board_brightness(100);  /* the BSP starts the backlight low: full, as the 7B player does (step 1b) */
    }

    if (!audio_out_start()) ESP_LOGE(TAG, "no sound output");
    patch_start();                              /* the patch last chosen */

    if (usb == ESP_OK) usb_midi_start(on_midi, NULL);
    ram_note("all started");
}
