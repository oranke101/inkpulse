# Third-party notices for the firmware image

Inkpulse's own code is under the [MIT license](LICENSE). The firmware image (`inkpulse-<version>-merged.bin`) also
contains parts of the following, linked by the ESP-IDF v6.1 build (from `inkpulse.map`). Their license texts come with
ESP-IDF; the summary is ESP-IDF's
[copyrights and licenses page](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/COPYRIGHT.html).

| Component | License |
|---|---|
| ESP-IDF (bootloader, drivers, HAL, system, heap, log, NVS, SPI flash, partition, PSRAM, timers and the other Espressif components) | Apache-2.0 |
| FreeRTOS kernel (original parts; Espressif's changes are Apache-2.0) | MIT |
| Mbed TLS / TF-PSA-Crypto (pulled in by ESP-IDF's system components) | Apache-2.0 |
| TLSF allocator (ESP-IDF heap) | BSD-3-Clause |
| Newlib C library (`esp_libc`) | BSD-style, as in ESP-IDF's `COPYING.NEWLIB` |
| Xtensa HAL and headers, Copyright (C) Tensilica Inc | MIT |
| GCC runtime (`libgcc`, `libstdc++`) | GPL-3.0 with the GCC Runtime Library Exception (no obligations for the image) |

The Apache License 2.0 text: https://www.apache.org/licenses/LICENSE-2.0.

The PC build's tests use Unity (MIT, [third_party/unity](third_party/unity)); Unity is not in the firmware image.
