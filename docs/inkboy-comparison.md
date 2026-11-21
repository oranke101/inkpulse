# sticky-breaker and InkBoy: per-pixel drive on two SPI e-paper controllers

Both projects make e-paper show motion the same way: instead of running one long waveform over a window, they run a
stream of very short refreshes and decide, pixel by pixel, which pixels take part in each one. A pixel that changes gets
a small budget of pulses; a pixel that does not change is never driven.

[InkBoy](https://github.com/kuslota/InkBoy) by kuslota (MIT) did this first on an SPI panel controller: a Game Boy
emulator on the Waveshare ESP32-S3-ePaper-1.54 V2 (SSD1681, 200×200) at about 30 updates per second. Its first public
release is dated 2026-10-12. sticky-breaker took the idea and
applies it to an SSD1677 driving the 800×480 panel of the Seeed reTerminal Sticky, for a 1-bit brick-breaker.

The implementations are independent. A direct comparison of InkBoy's driver and planner sources (`ssd1681_fast.c`,
`drive_counters.c`, `fast_display.c`, `gray_plan*.c`) with `targets/sticky/main/bsp/` found no shared code: the idea and
the controller-family command facts are the same, the code is not.

**Sources.** InkBoy is cited at commit `fb52785`. Its display driver lives in the submodule `components/esp32-ws154`
(commit `f0ab89d`), shortened to `WS/` below. sticky-breaker paths are relative to this repository. InkBoy's numbers are
its author's measurements on one board, and sticky-breaker's come from one E1005 unit. Neither set was re-measured for
this page.

## Side by side

| | InkBoy | sticky-breaker |
|---|---|---|
| Panel, controller | 200×200, SSD1681 (`README.md`) | 800×480, SSD1677, drawn as 400×240 at 2× (`ssd1677_pack.h`) |
| One RAM plane | 5,000 B (`SSD1681_FRAME_BYTES`) | 48,000 B (480 rows × 100 B) |
| SPI clock during play | 20 MHz, "the maximum the controller datasheet allows for writes" (`docs/how-it-works.md`); 10 MHz for full refreshes | 10 MHz; 20 MHz "not yet checked on screen" (`ssd1677_display.c`) |
| Content | Game Boy emulator: dithered 1-bit or four-shade greyscale | Original 1-bit game, logical pixels doubled to 2×2 |
| Update rate | ~30 updates/s on a fixed 33.334 ms slot schedule; busy scenes "may drop below 30 fps" | ~17.8 scans/s with one ball; 10–14 scans/s in busy scenes (`docs/how-it-works.md` §2, §8) |
| One pulse | One waveform frame: ~20 ms per scan dithered, ~14 ms greyscale | Two frames at 50 Hz, 40.1 ms activation (`docs/plan.md` §1) |
| Pulses per change | Dithered: separate black and white budgets, 1–8, default 8/8 (`docs/tuning.md`). Greyscale: 1–12 doses per transition | One budget for both directions: 6 in the game (2 frames × 6 pulses, D11), up to 15 |
| How the LUT is made | Patches the vendor's partial table: G0 shortened, G1 phase B zeroed so one active frame remains, frame-rate byte changed (`WS/components/ssd1681_fast/ssd1681_fast.c`, `vendor_load`) | Built from zeros: LUT1 phase A = VSL, LUT2 phase A = VSH1, a frame count and a frame rate; nothing else (`ssd1677_du_lut` in `ssd1677_pack.c`) |
| Plane bits (RED, BW) | 00 HOLD, 10 black, 01 white; 11 only for a weak greyscale drive | 10 black, 01 white; a stopped pixel is 11 (RED = BW = 1) |
| Counters | Bit-sliced: four 32-bit planes count 0–8 for 32 pixels at once (`WS/.../epd_fast/include/drive_counters.h`) | Packed 4-bit counter per logical pixel (48,000 B), plus a 12,000 B drive bitmap (`epd_scan.h`) |
| RAM plane swap | Turned off: `0x37` with F[6] = 0 ("disables automatic RAM ping-pong", `vendor_partial_prepare`) | Left on. Stopped pixels are 11, which the swap leaves alone. Rows driven in the last scan are rewritten (D10) |
| What one scan uploads | One contiguous row span covering rows nonzero in the new masks or in RAM, rounded out to 4 rows (`mixed_planes`). The greyscale HOLD scan always uploads the whole panel | Up to 8 row runs (rows with live counters plus rows driven in the last scan, gaps of ≤ 2 rows merged), each narrowed to the bytes driving now or in the last scan and sent with its own X window (`epd_scan_plan`) |
| End of a batch | One more activation with every pixel in HOLD ("HOLD ending") | No activation: the rows written since the last sync get the picture on both planes (`scan_sync`) |
| Analog power (`0x22` values) | `0xC0` once, then `0x0C` per scan; `0x03` after 0.75 s with nothing left to draw (`main/game_session.c`) | Same values: `0xC0` if off, `0x0C` per scan, `0x03` after 1.5 s idle (`EPD_IDLE_OFF_MS`) |
| Greyscale | Yes: partial doses per transition, a pixel-state model, retargeting, history and reversal corrections, two scans per slot ("pair mode") | No: 1 bit per pixel. Grey shows up only on moving objects that leave a pixel before its pulses are done |
| Cleaning during play | One vendor full refresh when a game session starts. During play the driver's 2,400-update cap is switched off (`ssd1681_enable_continuous_play`), and I found no periodic clean. Menus have a cap of 2,398 updates; mode changes and the transition test also clean | Factory full refresh at natural stops (ball lost, stage clear, pause, game over), a 10-minute backstop (`EPD_GAME_SAFETY_MS`), and the game asks for a break at 8 minutes. No idle wash (D8, D9) |
| OTP and LUT | Never `0x30`; LUTs only through volatile `0x32` from one fixed loader | Never `0x30`; LUTs only through `0x32` |
| Voltage registers | Always writes gate, source and VCOM (`0x03`, `0x04`, `0x2C`) from the vendor table. In greyscale, VSL can be set to −13/−11/−9 V instead of the stock −15 V, and VSH2 to 11 or 8.8 V for one weak transition | Never sends `0x03`, `0x04` or `0x2C`. It does write booster soft-start (`0x0C` as a command) once at init with fixed bytes |
| Safety enforcement | `tools/check_safety.py` fails the build if the driver's command set changes | Rules in docs and comments only; no automated check |
| Tests | Python scripts compile the real C sources against host fakes, including a fake SSD1681 RAM and window model (`WS/tests/`) | C unit tests (Unity) with a fake chip that swaps planes after every refresh (`tests/test_epd_scan.c`), plus a PC e-ink simulator (`targets/pc/eink_sim.c`) |

## What is the same, and why

The shared part is the idea, and it comes from how this controller family works. Both controllers keep two RAM planes,
read a pair of bits for every pixel, and use that pair to pick one row of a volatile waveform table loaded with `0x32`.
If only two rows drive and the rest do nothing, then the bits you write *are* the per-pixel drive decision. Both drivers
use the same encoding, (RED, BW) = 10 to drive towards black and 01 towards white. Both keep the analog supply on
between scans (`0x22` = `0xC0`, then `0x0C` for each scan without power cycling, `0x03` when idle). This saves InkBoy
"about 90 ms per update" (`docs/how-it-works.md`). Both keep a counter per pixel, re-arm it when the pixel's target
changes, and decrement it only after a scan was delivered. Both refuse `0x30`.

None of this is unique to either project. It follows from the Solomon Systech datasheets and from PaperBoy, which InkBoy
credits for the per-pixel approach.

## What differs, and why

Most of the differences follow from the hardware.

**Plane size.** An SSD1677 plane is almost ten times an SSD1681 plane. Writing both full planes takes 79.7 ms at 10 MHz
(measured, `docs/plan.md` §1), twice the 40 ms pulse. At 20 MHz, InkBoy's two 5,000 B planes take about 4 ms
(arithmetic). Row-limited uploads are therefore optional for InkBoy and essential for sticky-breaker: limiting them took
it from about 7.8 to about 18.4 scans per second (D10). InkBoy got there too. At `823265e` every scan uploaded both full
planes, and at `fb52785` it uploads one row span (`docs/power-management.md`). The real difference is one span versus up
to eight runs. sticky-breaker's ball near the bricks and paddle at the bottom would make one span cover most of the
screen: one growing window averaged 202 of 240 rows per scan, banded runs average 29.

**Plane swap.** After a differential refresh the controller copies or swaps its planes. InkBoy turns that off with `0x37`
and writes both planes as masks every time. Its RAM still holds the last scan's masks, so it has to zero rows that were
driven before, which is why its span includes the previous RAM span. sticky-breaker leaves the swap on. A stopped pixel
is 11, which survives the swap, so only rows driven in the last scan hold reversed bits and must be rewritten. Both
drivers therefore end up rewriting "rows driven last time", for different reasons. sticky-breaker did not use `0x37`
because it was "only partly probed" on the SSD1677 and would have to be re-sent after every reset (`docs/plan.md` §3,
D10). Whether `0x37` F[6] behaves on the SSD1677 as it does on the SSD1681 has not been verified here.

**Waveform.** InkBoy starts from the vendor's partial table and trims it to one active frame, keeping the vendor's
voltage and VCOM settings. sticky-breaker computes a minimal table from zeros (two rows, one phase) and never touches the
voltage registers. A pulse is two frames at 50 Hz. A 1-frame × 8-pulse shape ("B8") exists in the driver, but the game
does not use it, and the docs give no measured comparison of the two (B was "picked by side-by-side comparison on the
device", `ssd1677_display.c`). InkBoy's shorter pulses give it finer steps and a
higher scan rate.

**Content.** An emulator can change any pixel in any frame, wants four shades, and has to keep up with 59.7 Hz input.
That is why InkBoy has greyscale doses, a pixel-state model, a two-core planner and a strict slot schedule. A
brick-breaker moves a few small objects over a static screen. That is why sticky-breaker is 1-bit, sizes the ball and
caps its speed against the pulse budget (`src/game/game.h`, D15), and runs fixed-tick physics at 200 Hz that never waits
on the panel.

**Cleaning.** InkBoy cleans when a session starts and lets play run continuously; its docs warn that greyscale "can leave
faint trails". sticky-breaker uses the stops a game already has. Two earlier findings drive that choice. Washing the same
rows repeatedly left permanent marks on this panel, and the 2×4 shape left faint grey after banding sped scans up, so the
game uses 2×6 (D8, D9, D11).

## Trade-offs and what each could borrow

**Where InkBoy is ahead.** It has greyscale, a higher update rate, a faster SPI clock and one-frame pulses. Its
word-parallel counters touch 32 pixels per operation, where sticky-breaker steps pixel by pixel. Separate black and white
budgets would suit sticky-breaker's own finding that black-to-white is the weaker direction. Most clearly, InkBoy has a
build-time safety check on the command surface and a whitelist inside `send_command`. sticky-breaker states its safety
rules but does not enforce them in code. Candidates to borrow: trying 20 MHz (it would roughly halve upload time, but
must be checked on screen first), bit-sliced counters, a command whitelist with a check script, and split budgets.

**Where sticky-breaker's choices fit its case.** Multiple runs pay off on a tall panel with two separated moving bands;
on a 200-row panel a single span costs little. Building the LUT from zeros and leaving the voltage registers alone keeps
the waveform surface small. Cleaning at natural stops and the PC simulator came out of a game's needs. InkBoy could
borrow multi-run uploads if large separated changes become common, and the simulator idea for tuning without hardware.

**Caveats.** sticky-breaker's docs say the driver "never changes voltages". That is accurate for the voltage registers,
but init does write booster soft-start (`0x0C`), and this page has not checked those bytes against the SSD1677 defaults.
Neither project has data on long-term panel wear, and both say so.
