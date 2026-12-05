# Inkpulse — game-speed play on e-paper

**Inkpulse** is a collection of games in one firmware — today INKPULSE, the brick-breaker the collection is named after,
STARFALL and INKWELL: classic genres, with their own levels, art and sounds — first built for the
**Seeed reTerminal Sticky 3.97″ (E1005)**: ESP32-S3, an 800×480 SSD1677 e-paper panel, GT911 touch and a passive
buzzer. E-paper is slow — a normal partial refresh takes a few hundred
milliseconds — so the games exist to show off a display driver that drives **each changed pixel on its own** ("per-pixel
scans"): about 18 scans per second, with no full-screen flashing during play.

> **Panel safety.** The driver loads its own waveforms into the panel controller. Custom waveforms can wear or mark an
> e-paper panel, and their long-term effect is unknown. Read [Panel safety](#panel-safety) before you flash the firmware
> or reuse the driver. Use at your own risk.

## The games

Three games share one firmware. A start screen picks the game, PLAY or DEMO, and sound on or off; left alone, the
three demos take turns.

### INKPULSE — brick-breaker

![The 50 stages, zone 1](docs/mockups/stages_zone1.png)

- 50 stages in 5 zones of 10, then "ALL CLEAR" and a faster second lap.
- Bricks that take one, two or three hits, unbreakable bricks, item bricks, and eight light background patterns.
- Items: split ball (up to 3), wide or narrow paddle, shooter.
- Drag on the screen, or tilt the unit, to move the paddle; tap to launch and fire.

Design: [docs/plan.md](docs/plan.md) §12.

### STARFALL — missile defence

![STARFALL, wave 9 (a rendered frame): a chain burst, and a shell on its way to the X](docs/media/starfall_wave9.png)

Tap-only missile defence on a moon colony: meteors fall as trails onto six domes and two flak towers; tap a point and a
shell from the nearer tower bursts there into a ring that destroys any meteor inside it — and a destroyed meteor bursts
too, so chains clear the sky. Waves get faster and add splitting meteors and a drifter that drops more. Between waves a
bonus count for standing domes and unused shells is when the panel gets its clean. It shows the driver with many small
movers at once instead of one ball and a paddle. Design and measurements: [docs/plan.md](docs/plan.md) §13.

### INKWELL — tilt maze

![INKWELL, stage 26 (a rendered frame): the ball top left, holes along the path, the goal top right](docs/media/inkwell_stage26.png)

Tilt the unit to roll a ball through a maze, past holes (the ink wells), to the goal — 30 stages against the clock. The
board's accelerometer is the controller; the buzzer clicks when the ball hits a wall, louder and higher the faster it
hits. Everything but the ball is static, so it shows game-speed feedback with the lightest panel load of the three.
Design: [docs/plan.md](docs/plan.md) §14–15.

All three games have a computer player for the demos, and all three also run on the PC (SDL3), with an e-ink simulator
that models what the panel shows.

## Install on a Sticky (no build needed)

Inkpulse replaces the firmware the Sticky runs now; it stores nothing on the device. At every boot it disarms the RTC's
alarm and timer (another firmware may have left one set; an armed RTC keeps the Sticky from switching off) and leaves
the clock's time alone. Read [Panel safety](#panel-safety) first.

**Display controller:** Inkpulse needs the SSD1677 panel controller. Seeed's units made from about November 2026 have
the newer SSD2677 (Seeed PCN20261111-001), which Inkpulse does not support yet: on those it shows a notice instead of the
games. A unit does not show which one it has, so the notice is how you find out; going back (below) is one write.

- **From Sticky Playground** (once listed): open the [Firmware page](https://www.seeedstudio.com/sticky/playground/firmware/),
  pick Inkpulse and select **Flash Now**. Use desktop Chrome or Edge and a USB data cable.
- **From a release:** first back up the whole flash if you want to be able to return to exactly what the Sticky runs
  now (see the box under [Build and flash the device](#build-and-flash-the-device)). Then download
  `inkpulse-<version>-merged.bin` from
  [Releases](https://github.com/oranke101/inkpulse/releases), check it against the release's SHA-256, and write it at
  offset `0x0` with [esptool](https://docs.espressif.com/projects/esptool/):

  ```sh
  esptool --chip esp32s3 -p <port> -b 460800 write-flash 0x0 inkpulse-1.0.0-merged.bin
  ```

  (esptool 4.x spells it `esptool.py ... write_flash`.) The Sticky's USB port is a USB-serial bridge; the port shows up
  as `/dev/cu.usbmodem…` on macOS, `/dev/ttyACM…` on Linux, `COM…` on Windows.

**Going back:** Seeed publishes the official firmware as one image to write at `0x0`: download
`reterminal_sticky_1_2_0.bin` (`firmware-official-v1.2.0`, or a newer one) from the
[Releases of Seeed-Projects/OSHW-reTerminal-Sticky](https://github.com/Seeed-Projects/OSHW-reTerminal-Sticky/releases), check it against the release's `SHA256SUMS`, and write it
like the Inkpulse image (`esptool --chip esp32s3 -p <port> -b 460800 write-flash 0x0 reterminal_sticky_1_2_0.bin`).
Or flash the official firmware from Sticky Playground in the browser, or restore the full backup you made.

## How it works

**In short.** A normal e-paper update runs one waveform over a whole window, and nothing new can start until it finishes
(183 ms even for the fastest one). This driver gives every changed pixel its own pulse counter instead. About 18 times a
second (with one ball in play) it sends one short pulse to just the pixels that still need one, so each new frame joins
the next scan instead of waiting. Only the rows that need driving are sent, and the panel is cleaned with a full refresh
only at natural stops (ball lost, stage clear, goal, between waves, pause). **The full explanation, with measurements, diagrams
and a simulator you can run on a PC, is in [docs/how-it-works.md](docs/how-it-works.md).**

- **Game cores** (`src/game/` INKPULSE, `src/starfall/` STARFALL, `src/inkwell/` INKWELL): plain C11 with no target
  headers, fixed 200 Hz tick, integer maths. Each draws whole 400×240 1-bit frames; the target compares frames and sends only the changed rectangles.
- **Display driver** (`targets/sticky/main/bsp/`): the panel is drawn as a logical 400×240 screen, doubled to 800×480.
  In scan mode each changed pixel gets a few short drive pulses spread over the next scans, so a moving ball is drawn
  dark enough to follow while the rest of the screen is left alone. A game never waits for the panel. A factory full refresh cleans the panel
  only at natural stops (ball lost, stage clear, goal, between waves, pause, game over).
- **Targets**: `targets/sticky` (ESP-IDF firmware) and `targets/pc` (SDL3 games, headless tools, e-ink simulator).

Design notes, measurements and the reasons behind each choice are in [docs/plan.md](docs/plan.md) and
[docs/decisions.md](docs/decisions.md).

## Build and play on the PC

Needs CMake ≥ 3.20, a C11 compiler, and SDL3 for the playable game (macOS: `brew install sdl3`). Without SDL3 only the
tests and the headless tool are built.

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build -j8      # unit tests
./build/targets/pc/inkpulse     # play INKPULSE
./build/targets/pc/starfall     # play STARFALL (--demo: the computer plays)
./build/targets/pc/inkwell      # play INKWELL
```

| Input | Action |
|---|---|
| Mouse x / Left, Right | move the paddle |
| Space or click | launch the ball; fire while the shooter is active |
| P | pause |
| E | e-ink simulator on/off |
| 1 / 2 | simulate 9 / 18 scans per second |
| M | mute |
| Esc | quit |

Options: `--sim` (start with the simulator on), `--scans N`, `--pulses P`, `--seed S`, `--stage N`, `-v` (log events).

STARFALL: click = tap (fire; start, resume or restart when stopped), Space = start / resume, P = pause, D = demo on/off,
E = simulator on/off (on by default), 1 / 2 = 9 / 18 scans per second, M = mute. Options: `--raw`, `--demo`, `--wave N`,
`--seed S`, `--scans N`, `--pulses P`, `-v`.

INKWELL: the mouse's offset from the window centre tilts the board (or the arrow keys, full tilt while held); click or
Space = start / resume / restart, P = pause, E = simulator on/off, 1 / 2 = 9 / 18 scans per second, M = mute. Options:
`--raw`, `--stage N`, `--scans N`, `--pulses P`, `-v`.

### Headless tool

`./build/targets/pc/inkpulse_headless` runs without SDL:

- `sweep` — how dark a ball of each size and speed looks on the simulated panel.
- `shots` — the same for shots.
- `play --seconds N [--out DIR --every MS]` — the computer player plays the real game through the simulator and prints
  statistics; with `--out` it writes target frames (`.pbm`) and simulated panel frames (`.pgm`).

`./build/targets/pc/inkpulse_scanload [--seconds S] [--act-ms MS] [--us-per-byte US] [--scene K]` runs the load scenes
(`targets/sticky/main/load_scene.c`) through a model of the scan driver and prints bytes, rows and runs per scan and the
modeled scan rate per scene; the device app `load` runs the same scenes on the panel.

`./build/targets/pc/starfall_headless run [--seed S] [--wave W]` plays one STARFALL demo game and prints, per wave, the
objects alive and the scan load from the same driver model; `games --seeds N` prints how far the demo player gets.

`./build/targets/pc/inkwell_headless run [--stage S]` rolls the INKWELL ball with a wandering tilt through the same
driver model and prints the load per attempt; `games --seeds N` prints how far the demo player gets; `pbm --stage S FILE`
writes a stage's picture.

`./build/tools/stage_sheet out.bmp 1 10 2` renders stages 1–10 as a contact sheet (see `tools/stage_sheet.c`).

## Build and flash the device

Needs [ESP-IDF](https://docs.espressif.com/projects/esp-idf/) v6.1.

```sh
idf.py -C targets/sticky -B build-game -DINKPULSE_APP=game build
idf.py -C targets/sticky -B build-game -p <port> flash
```

> **Back up the whole flash first.** The firmware has its own partition table and replaces whatever the device ran.
> Save all 32 MB with `esptool -p <port> read-flash 0 0x2000000 backup.bin` (over the Sticky's CH343 USB-UART a
> single big read can fail; reading in 1 MB pieces works) and restore with `esptool -p <port> write-flash 0 backup.bin`
> (esptool 4.x: `esptool.py … read_flash` / `write_flash`).

**Release package.** `tools/package_release.sh` (ESP-IDF active) builds the `game` app in a fresh build directory and
writes `dist/inkpulse-<version>-merged.bin`, one image to write at offset `0x0`, with its SHA-256. The version is in
`targets/sticky/version.txt`; tag the release commit `v<version>`.

`INKPULSE_APP` picks the app:

| Value | App |
|---|---|
| `game` (default) | all three games: a start screen with INKPULSE, STARFALL and INKWELL, PLAY or DEMO each, and SOUND ON/OFF (touch a box, or UP = next, DOWN = start); with no choice for 30 s the three demos take turns until a tap or button, for at most 30 minutes; then the start screen stays still until someone picks a box |
| `demo` | straight into the unattended INKPULSE demo |
| `starfall` | straight into the unattended STARFALL demo |
| `tour` | stage tour for checking the stage designs, with photo stops |
| `bringup` | bring-up test: test pattern, touch, buttons, buzzer |
| `soak`, `gaps`, `shapes` | display soak and automated driver tests used while tuning the driver |
| `iwtour` | INKWELL stage tour for checking the stage designs: from stage 11, each stage held still for a photo (one beep), then the demo plays it; DOWN = next stage |
| `load` | automated display load test for STARFALL-like scenes: the scene matrix of `inkpulse_scanload`, per-scene driver numbers in the log (`load_app.c`) |

`-DINKPULSE_NOTICE=1` makes the game builds show the SSD2677 notice on any panel, to look at it.

On the device, INKPULSE: drag on the screen, or tilt the unit sideways, to move the paddle (the angle you hold it
at when you launch counts as level); tap to launch, resume, restart or fire; UP = tap,
DOWN = pause. STARFALL: tap to fire (or to start a wave, resume, restart); UP = start / resume; DOWN = pause. INKWELL:
tilt the unit to roll the ball (the angle you hold it at when you tap to start counts as level); tap or UP = start /
resume; DOWN = pause. In all three,
pause and then DOWN, or a tap at GAME OVER, goes back to the start screen; hold the power button for 2 s to switch off.

### Panel safety

The driver loads its own waveforms into the panel controller. It only ever writes them to volatile memory (`0x32`),
never programs the controller's OTP (`0x30`) and leaves the drive voltages (gate, source, VCOM) at the controller's
values; in the games it cleans with a factory full refresh at natural stops, with a 10-minute backstop. Even so,
custom waveforms can wear or mark an e-paper panel and their long-term effect is unknown. Earlier tests showed that
washing the same rows over and over can leave permanent marks, which is why the games clean only with the factory full
refresh at natural stops. Everything here was tested on a single unit, indoors at about 25–30 °C. **Use at your own
risk.**

## Repository layout

```
src/game/        INKPULSE core: rules and physics, rendering, stages, backgrounds, demo player, sounds, framebuffer
src/starfall/    STARFALL core: rules, rendering, sounds, demo player
src/inkwell/     INKWELL core: rules and ball physics, stages, rendering, sounds, demo player
src/hal/         hardware abstraction headers shared with the driver
targets/pc/      SDL3 games, e-ink simulator, headless tools, scan-budget model of the driver
targets/sticky/  ESP-IDF firmware; main/bsp/ holds the display, touch, accelerometer and board driver
tests/           unit tests: game core (plain C) and driver (Unity)
tools/           stage contact sheet, serial logger and log viewer, release packaging, Seeed registry entry (registry/),
                 simulator GIF (make_sim_gif.py) and the docs figures (figures/)
docs/            how it works, plan and measurements, decision log, release notes, InkBoy comparison, mockups, media
third_party/     Unity test framework (MIT)
```

How the display driver works — refresh modes, the refresh policy and its game mode, banded scans — is described in
[targets/sticky/main/bsp/README.md](targets/sticky/main/bsp/README.md).

## Prior art and where the driver comes from

Driving e-paper pixel by pixel for games is not a new idea. [PaperBoy](https://gitlab.com/zephray/paperboy) by Wenting
Zhang runs a Game Boy emulator at 60 fps on the M5PaperS3 by driving the raw panel directly from the MCU, and
[InkBoy](https://github.com/kuslota/InkBoy) by kuslota brings the idea to an SPI panel controller (SSD1681, a 1.54″
board, ~30 fps) with per-pixel drive counts. This project applies the approach to the SSD1677 controller and the larger
800×480 panel of the Seeed reTerminal Sticky; [docs/inkboy-comparison.md](docs/inkboy-comparison.md) compares the two
drivers in detail.

**Why not the factory driver?** The factory driver refreshes one window at a time with the panel's built-in waveforms
and waits for each to finish: about 0.5 s for a partial refresh, 183 ms for the fastest DU waveform, so about 5 updates
a second at best ([how-it-works §1](docs/how-it-works.md#1-why-e-paper-is-slow)). That suits a normal screen. Game speed
needs the driver's own waveform, loaded into volatile memory only, and a scheduler that drives each changed pixel on its
own, about 18 scans a second. That cannot be done through the factory driver, so this driver is separate.

The driver itself was first written for my own, unpublished experiments with this panel; this repository is an open
version for the Sticky, with the game-mode refresh policy and multi-run banded scans added for these games. It is a demo driver for
one board, not a general e-paper library: the waveform and command order were measured on this panel.

## License

[MIT](LICENSE): everything in this repository, the display driver included. Unity is © its authors, MIT ([third_party/unity](third_party/unity)).
The firmware image also contains ESP-IDF and other components under their own licenses: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Author

Andrew B. Kim — [oranke101](https://github.com/oranke101) on GitHub, u/oranke101 on Reddit.
