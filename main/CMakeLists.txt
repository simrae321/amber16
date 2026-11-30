# SPDX-FileCopyrightText: 2026 S. Rae
# SPDX-License-Identifier: Apache-2.0
idf_component_register(
    SRCS "main.c" "board.c" "lv_mem_psram.c" "usb_core.c" "usb_midi.c" "synth.c" "engine.c" "fx.c" "arp.c" "seq.c" "steps.c" "smf.c" "demos.c" "patch.c" "sd.c" "scope.c" "audio_out.c" "ui.c" "random.c" "rec.c" "rec_core.c" "play.c" "play_core.c" "drums.c" "switcher.c" "chord.c"
    INCLUDE_DIRS "."
)

# LVGL calls the PSRAM memory functions in lv_mem_psram.c, but it is linked after
# this component, so make sure the linker keeps them.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u lv_malloc_core")
