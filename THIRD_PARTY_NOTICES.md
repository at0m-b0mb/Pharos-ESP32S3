# Third-party notices

Pharos is released under the [MIT License](LICENSE). The firmware image is
built from, and contains, the open-source work listed here. Each is used
under its own licence, unmodified unless noted, and each licence's full text
ships with the component it covers: in ESP-IDF itself, or under
`managed_components/` once the build has fetched the dependencies pinned in
[`main/idf_component.yml`](main/idf_component.yml).

## In the firmware image

| Work | Used for | Licence |
|---|---|---|
| [ESP-IDF](https://github.com/espressif/esp-idf) (Espressif Systems) | SDK, drivers, Wi-Fi and Bluetooth libraries, bootloader | Apache-2.0 |
| [FreeRTOS kernel](https://www.freertos.org/) (in ESP-IDF) | Scheduler | MIT |
| [Apache NimBLE](https://github.com/apache/mynewt-nimble) (in ESP-IDF) | Bluetooth LE host, built observer-only | Apache-2.0 |
| [Mbed TLS](https://github.com/Mbed-TLS/mbedtls) (in ESP-IDF) | Linked by the SDK | Apache-2.0 |
| [newlib](https://sourceware.org/newlib/) (in ESP-IDF) | C library | BSD-style licences |
| [LVGL](https://github.com/lvgl/lvgl) (LVGL Kft) | Graphics library | MIT |
| Waveshare `esp32_s3_touch_amoled_1_75c` and `esp_lcd_touch_cst9217` | Board support, touch driver | Apache-2.0 |
| Espressif components: `esp_lvgl_adapter`, `esp_lcd_co5300`, `esp_lcd_touch`, `esp_lcd_panel_io_additions`, `esp_io_expander`, `esp_codec_dev`, `esp_lv_decoder`, `esp_lv_fs`, `esp_mmap_assets`, `button`, `knob`, `cmake_utilities` | Display, touch, audio and build support | Apache-2.0 |
| Espressif `esp_new_jpeg` | Fetched as a dependency of the display adapter | Espressif MIT (for use with Espressif chips) |
| [FreeType](https://freetype.org/) | Fetched as a dependency of the display adapter | FreeType License (FTL) |
| [libpng](http://www.libpng.org/pub/png/libpng.html) | Fetched as a dependency of the image decoder | libpng licence |
| [zlib](https://zlib.net/) | Fetched as a dependency of the image decoder | zlib licence |
| [Inter](https://github.com/rsms/inter) (The Inter Project Authors) | The interface's typeface, converted to bitmap fonts by [`tools/fonts/build_fonts.py`](tools/fonts/build_fonts.py) with tabular digits made the default | SIL Open Font License 1.1 - [`assets/fonts/inter/LICENSE.txt`](assets/fonts/inter/LICENSE.txt) |
| [Font Awesome Free](https://fontawesome.com/) 5 (Fonticons, Inc.), as distributed with LVGL | Three symbols (charge, USB, mute) merged into the fonts | SIL Open Font License 1.1 |

## Used to build, not shipped in the image

| Work | Used for | Licence |
|---|---|---|
| [lv_font_conv](https://github.com/lvgl/lv_font_conv) | Converting Inter to LVGL fonts | MIT |
| [fontTools](https://github.com/fonttools/fonttools) | Preparing the fonts | MIT |
| [Blender](https://www.blender.org/) | Rendering the keeper and the props from the scripts in `tools/avatar/` | GPL-2.0-or-later (the tool; the renders and the scripts' output are this project's own) |
| [ESP Web Tools](https://github.com/esphome/esp-web-tools) | The browser installer page loads it; it is not part of the firmware | Apache-2.0 |

## Names

Product and company names that appear in the detection catalogue and the
documentation (for example the makers of cameras, trackers and test tools
the device can recognise) are the trademarks of their owners. They are used
only to say what was detected. Pharos is not affiliated with, endorsed by or
sponsored by any of them, and none of their logos or artwork is used: every
picture on the device is an original model.
