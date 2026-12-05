# Inkpulse

## What it is

Three games at game speed on the Sticky's e-paper, in one firmware — classic genres, with their own levels, art and
sounds:

- **INKPULSE**, a brick-breaker: 50 stages in 5 zones, bricks that take one to three hits, items (split ball, wide or
  narrow paddle, shooter).
- **STARFALL**, tap-only missile defence: meteors fall onto six domes; tap a point and a shell bursts there into a ring,
  and destroyed meteors burst too, so chains clear the sky.
- **INKWELL**, a tilt maze: tilt the unit to roll a ball past holes to the goal, played with the board's accelerometer;
  the buzzer clicks when the ball hits a wall.

The display driver gives every changed pixel its own few drive pulses, about 18 scans a second, so a moving ball is
drawn without full-screen flashing. The panel is cleaned with the factory full refresh only at natural stops (ball
lost, stage clear, goal, pause, between waves). How it works, with measurements:
[how-it-works.md](https://github.com/oranke101/inkpulse/blob/v1.0.0/docs/how-it-works.md).

Fully offline: no Wi-Fi, no SD card, nothing stored on the device.

Needs the SSD1677 panel controller. Units with the newer SSD2677 (Seeed's from about November 2026) are not supported
yet: they show a notice instead of the games. The official firmware puts them back:
[Seeed-Projects/OSHW-reTerminal-Sticky Releases](https://github.com/Seeed-Projects/OSHW-reTerminal-Sticky/releases), or Sticky Playground.

## Controls

- Start screen: touch a box (INKPULSE, STARFALL or INKWELL, PLAY or DEMO, SOUND ON/OFF), or UP = next, DOWN = start.
  With no choice for 30 s the three demos take turns until a tap or a button; after 30 minutes untouched they stop and
  the start screen stays still until someone picks a box.
- INKPULSE: drag, or tilt the unit sideways, to move the paddle; tap to launch, resume, restart or fire; UP = tap,
  DOWN = pause.
- STARFALL: tap to fire (or to start a wave, resume, restart); UP = start / resume; DOWN = pause.
- INKWELL: tilt to roll the ball (the angle you hold the unit at when you tap to start counts as level); tap or UP =
  start / resume; DOWN = pause.
- In all three: pause and then DOWN, or a tap at GAME OVER, goes back to the start screen. Hold the power button for 2 s to
  switch off.

## Panel safety

The driver loads its own waveforms into the panel controller. It writes them only to volatile memory (`0x32`), never
programs the controller's OTP (`0x30`), and leaves the drive voltages at the controller's values. Even so, custom
waveforms can wear or mark an e-paper panel and their long-term effect is unknown. Tested on a single unit, indoors at
about 25–30 °C. Use at your own risk.

## Source

- Project: https://github.com/oranke101/inkpulse — MIT, the display driver included.
- `source/` holds `LICENSE`, `README.md`, `src/` and `targets/sticky/` from the project's `v1.0.0` tag, plus a copy of
  `LICENSE` in `targets/sticky/`. GitHub Actions builds `source/targets/sticky` with ESP-IDF v6.1 for `esp32s3`; a plain
  `idf.py build` there gives this firmware.

Submitted by the project author, Andrew B. Kim.

## Physical-device test record: 1.0.0

Reported by the project author. <!-- TODO: fill in after testing the CI-built package -->

- Hardware: Seeed reTerminal Sticky E1005 (ESP32-S3, 32 MB flash, 8 MB PSRAM).
- Firmware: Inkpulse 1.0.0, the `firmware-inkpulse-1.0.0` artifact from this pull request's build, installed at
  `0x0` / `0x8000` / `0x10000`.
- Toolchain: ESP-IDF v6.1 (registry CI).

| Check | Result |
| --- | --- |
| Power-on: boots to the start screen | TODO |
| Main workflow: play INKPULSE, STARFALL and INKWELL, and watch the three demos take turns | TODO |
| Touch and buttons: taps, drag, UP/DOWN, SOUND ON/OFF, power off by holding the power button | TODO |
| Reboot: comes back to the start screen (nothing is stored) | TODO |
| USB reconnection and repeat install over the same package | TODO |
