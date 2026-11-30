# Third-party software

Amber 16 is Copyright 2026 S. Rae and licensed under the Apache License 2.0 (see `LICENSE` and
`NOTICE`). All the code in this repository is the project's own. It builds on the work of others,
downloaded by the build, each under its own licence.

## Downloaded by the build (`managed_components/`, not in this repository)

| Component | Author | Licence |
|---|---|---|
| ESP-IDF (the framework itself), including the USB host stack | Espressif Systems | Apache 2.0 |
| `waveshare/esp32_p4_wifi6_touch_lcd_7b`: the board support package (screen, touch, I2C, the codec) | Waveshare | Apache 2.0 |
| `espressif/esp_codec_dev`, `espressif/esp_lvgl_adapter` and the other components it brings in | Espressif Systems | Apache 2.0 |
| `lvgl/lvgl` 9.5: the graphics library, including its Montserrat font | LVGL Kft | MIT (Montserrat: SIL Open Font Licence 1.1) |

The board support package also brings in some general libraries (FreeType, libpng, zlib, QOI and
others) under their own permissive licences, which the synth doesn't use directly.

Each component's own `LICENSE` file is in `managed_components/` after a build.

## Music
The demo pieces in `main/demos.c` are either arrangements of works composed before 1929 (J. S. Bach,
J. Pachelbel, E. Grieg, E. Satie), which are in the public domain, or original pieces written for
this project.
