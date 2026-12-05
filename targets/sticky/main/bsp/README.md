# Display and touch driver (Seeed reTerminal Sticky 3.97")

The driver behind the game on the Sticky: an SSD1677 e-paper panel (800x480) with a GT911 touch controller. Its goal is
game-speed updates on e-paper: the game draws into a plain framebuffer and never waits on the panel.

It is a demo driver for this one board, not a general e-paper library: the waveforms and the command order were measured
on this panel (one unit).

If you reuse this driver, keep its [panel safety](#panel-safety) rules: custom waveforms can permanently mark an e-paper
panel.

## Files

| File | Role |
|---|---|
| `ssd1677_display.c/.h` | Display backend: SPI, BUSY handling, the refresh task, refresh modes. Implements `hal_display_*` and the SSD1677-specific calls. |
| `esp32s3_display.h` | Display contract shared by the target sources (init, wait for visible, deep-sleep pin hold, statistics). |
| `ssd1677_pack.c/.h` | Pure conversion: logical 400x240 1bpp picture to panel rows (2x), window addresses, the own DU waveform table, chip detection. |
| `epd_scan.c/.h` | Pure state of the per-pixel scans (counters, drive bits, banded row runs). |
| `epd_policy.c/.h` | Pure refresh policy: decides which refresh to run next from the stream of presents and the clock. |
| `touch_gt911.c/.h` | GT911 touch backend (`hal_touch_read`). |
| `accel_lsm6.c/.h` | LSM6DS3TR-C accelerometer backend (`hal_accel_read`), for tilt input. |
| `i2c0.c/.h` | The shared I2C0 bus (RTC, accelerometer). |
| `rtc_pcf8563.c/.h`, `pcf8563_clear.c/.h` | At every boot, disarms the PCF8563 RTC's alarm and timer and clears its flags (D47): its INT line can turn the unit on and keep it on when the power latch is cut. `pcf8563_clear` is the pure write list. |
| `board.h`, `board_init.c` | Pins and board power sequencing (power latch, peripheral power, sleep holds). |
| `esp32s3_cmp.h`, `esp32s3_uptime.h` | Small helpers (qsort comparison, uptime in ms). |

`ssd1677_pack`, `epd_scan`, `epd_policy` and `pcf8563_clear` contain no hardware calls and are compiled and tested on the PC
(`tests/test_epd_policy.c`, `tests/test_epd_game.c`, `tests/test_pcf8563.c`, and `tests/test_epd_scan.c`, which also links
`ssd1677_pack.c`).

## How drawing works

The game draws a logical 400x240 1bpp picture. The driver doubles it to the panel's 800x480. `present()` copies the changed
rows into a shadow buffer, hands the range to the refresh task and returns at once. The refresh task owns the panel: it
asks `epd_policy` for the next action, packs the rows, sends them over SPI and waits on BUSY. Presents that arrive while the
panel is busy are merged (union of their row ranges) into the next refresh.

## Refresh modes

The mode is fixed at build time (`EPD_MODE_DEFAULT`, B); the driver drops to A if a scan fails or the chip is an SSD2677
(on an SSD2677, A uses the factory differential waveform: no custom waveform is loaded; untested). On an SSD2677 the game
builds do not start the games: they show one notice with the factory full refresh (`notice.c`, D48).

- **A**: own short DU waveform (5 frames at 50 Hz, about 183 ms per refresh), powering the panel on and off around each
  refresh. Also the fallback if a scan fails.
- **C**: the same DU waveform with the analog power kept on between refreshes.
- **B**: per-pixel scans. Every changed pixel gets a counter of N pulses; each scan (2 frames) pushes every pixel with a
  nonzero counter one pulse towards its target. A new picture joins the next scan instead of waiting for a whole refresh,
  so motion looks continuous. The driver's default shape is 2 frames x 4 pulses; the game sets 2 x 6 (below).
- **B8**: like B with 1 frame x 8 pulses.

The game uses B with a 2x6 scan shape, set with `esp32s3_display_set_scan_shape()`; more pulses give a darker, more complete
black at a lower scan rate.

## Refresh policy and game mode

`epd_policy` is a state machine with the clock passed in. Its actions are: factory full refresh (FULL), factory partial
refresh (PART), idle wash (WASH), DU or scan accept (DU), one scan (SCAN) and analog power off (OFF).

In normal mode, large changes use PART, a rest after DU drawing washes the dirty rows, and a count of DU refreshes triggers
a FULL. Game mode (`esp32s3_display_set_game_mode()`) changes this because a game constantly changes the same rows:

- No factory partial refresh for big changes: they are drawn like any other change.
- No idle wash. A wash re-drives every pixel in its rows; washing the same rows over and over left permanent marks on a
  panel (after 36 washes in a row). The factory full refresh is DC-balanced and is the cleaning step instead.
- A safety FULL 10 minutes after the last clean (`EPD_GAME_SAFETY_MS`), time-based because the number of updates depends on
  the scan rate.
- The app asks for a clean at natural stops (between levels, game over, pause) with `esp32s3_display_request_clean()`, so
  in practice the safety FULL is only a backstop.

## Banded scans

A scan writes only the bytes that need it: per row, the bytes with live counters plus the bytes driven in the last scan
(after the chip's plane swap those bytes hold the opposite bits and must be rewritten; every other written byte holds equal
bits on both planes, which no swap changes). They are sent as up to `EPD_SCAN_MAX_RUNS` rectangles, each a run of rows as
wide as the union of its rows' byte spans (one RAM X window per run); gaps of up to `EPD_SCAN_MERGE_GAP` rows are joined,
and when there are more fragments the smallest gaps are merged (writing extra rows and bytes is safe). So a ball and a
paddle far apart cost only their two small rectangles, not everything between them or the rest of their rows. When all
counters reach zero, or a scan is cancelled, the bytes written since the last sync are rewritten with the picture on both
planes. The invariant, checked against a fake chip in `tests/test_epd_scan.c` under two plane-swap models (whole RAM, or
only the last RAM window): before and after every scan, no pixel outside the rectangles being written has RED != BW. The
`epd:` line reports rows and RAM data bytes (both planes) per scan.

## Panel safety

- Waveforms are loaded only through the volatile waveform register `0x32`. The OTP program command `0x30` is never sent.
- The drive voltages (gate, source, VCOM) are left at the controller's values; init only sets the booster soft-start.
- A full refresh is always kept as the safety net; game mode only defers it to natural stops.
