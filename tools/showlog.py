#!/usr/bin/env python3
"""Print ESP-IDF log lines from a Sticky serial log, skipping boot noise.

Serial noise can split UTF-8 characters, so bytes are decoded with errors='replace' (macOS tr/sed choke on such
logs). Optional regex filters the lines.

    python3 tools/showlog.py boot.log [N] [REGEX]
"""
import re
import sys

text = open(sys.argv[1], "rb").read().decode("utf-8", "replace").replace("\r", "")
n = int(sys.argv[2]) if len(sys.argv) > 2 else 60
pat = re.compile(sys.argv[3]) if len(sys.argv) > 3 else None
skip = re.compile(r"boot:|boot\.esp32s3|esp_image|cpu_start|heap_init|spi_flash|esp_psram|octal_psram|sleep_gpio|"
                  r"app_init|efuse_init|main_task|esp_core_dump|MSPI Timing|clk:")
lines = [l for l in text.split("\n") if re.match(r"^[IWE] \(", l) and not skip.search(l) and (pat is None or pat.search(l))]
print("\n".join(lines[-n:]))
