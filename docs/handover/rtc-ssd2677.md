# Handover — RTC clear at boot, SSD2677 notice screen, restore link (before 1.0.0)

Delete this file when the work is merged. Read AGENTS.md and CLAUDE.md first.

## Working rules for this task

- Work in a git worktree on branch `feature/rtc-ssd2677`, made from `main`:
  `git -C ~/dev/inkpulse worktree add ../inkpulse-rtc -b feature/rtc-ssd2677 main`, then work in `~/dev/inkpulse-rtc`.
- Commit on the branch in sensible units (AGENTS.md §5). **Do not merge into `main`, do not push, do not flash.** Another
  session reviews the branch and merges it; the device check comes later with the whole 1.0.0 image.
- Plan first (a short plan section in `docs/plan.md` with an expert persona review, AGENTS.md §5), then implement.
- Regression tests first where the logic is pure. PC build + `ctest`, and both device builds
  (`-DINKPULSE_APP=game` and `-DINKPULSE_APP=iwtour`) must be clean before you report.
- When done, report: branch head, commits, test results, what was not verified (everything on the device), open points.

## 1. Clear the RTC's alarm and timer at boot (decision D47)

**Facts** (measured on the E1005 and matching the board schematic in Seeed's public repository
[Seeed-Projects/OSHW-reTerminal-Sticky](https://github.com/Seeed-Projects/OSHW-reTerminal-Sticky), Rev V01):

- The RTC is a PCF8563 at I2C0 address 0x51 (SDA 1, SCL 0 — the same bus as the accelerometer at 0x6A, the fuel gauge
  at 0x55 and a temperature sensor at 0x44). It runs from an always-on LDO.
- Its INT output (open drain, active low) is wired straight to the 3.3 V regulator's enable path — the same node the
  power button and the power latch pull. So:
  - an alarm or timer interrupt **turns the unit on from off** (measured: a 120 s timer set before power-off turned the
    unit on after ~2 min; on boot Control_2 read TF + TIE, reset reason power-on);
  - **while INT is asserted, cutting the latch does not turn the unit off** (measured: with TF left set, power-off fell
    through to deep sleep). Inkpulse then sleeps on battery at ~24 mA instead of turning off.
- Inkpulse never uses the RTC, but other firmware on the same unit can leave an alarm or timer armed.

**Task:** on every boot (all apps), after the power latch is set, clear the RTC's interrupt state:
Control_2 (0x01): clear AF, TF, AIE, TIE; alarm registers 0x09–0x0C: set AE (bit 7) to disable each alarm field;
timer control (0x0E): TE = 0 (lowest timer frequency is fine). Do not touch the time registers or CLKOUT. Check every
value against the PCF8563 datasheet, not this list. A pure function that builds the register writes, tested on the PC,
plus the I2C writes in the device target. I2C0 is created today inside `targets/sticky/main/bsp/accel_lsm6.c`; give the
board one shared I2C0 bus instead of opening it twice. Log one line at boot (what Control_2 held before, and that it was
cleared). An I2C error must not stop the boot (log it; AGENTS.md "error paths").

## 2. A notice screen on the SSD2677 (decision D48)

**Facts:** Seeed's units made from about November 2026 have an SSD2677 panel controller instead of the SSD1677
(Seeed PCN20261111-001). Its public command set has no waveform (LUT) write, so the per-pixel scans — the whole point of
Inkpulse — cannot run. Buyers cannot tell which controller a unit has. The driver already detects it
(`ssd1677_chip_from_busy`, `esp32s3_display_chip_name()`, log line "display chip …") and drops to factory waveforms;
that path has never run on a real SSD2677.

**Task (user's choice):** when the controller is an SSD2677 (or unknown?) do not start the games. Show one still notice
with the factory full refresh, e.g. "INKPULSE needs the SSD1677 display controller. This unit has the newer SSD2677,
which is not supported yet." and how to go back (the official firmware, see 3). Keep the power button working (hold 2 s
= off). Decide what "unknown" does and record it. Keep it small; no SSD2677 support work.

Docs: README (install section and compatibility), `tools/registry/firmware.json` `compatibility.notes` (≤ 400 chars),
`tools/registry/README.md`, `docs/releases/v1.0.0.md` known limits, `docs/how-it-works.md` §9 (the SSD2677 line),
`targets/sticky/main/bsp/README.md`. State it plainly once per document; do not over-explain.

## 3. Restore link (docs only)

Seeed publishes the factory firmware as one image to write at `0x0`: Releases of
[Seeed-Projects/OSHW-reTerminal-Sticky](https://github.com/Seeed-Projects/OSHW-reTerminal-Sticky/releases)
(latest `firmware-official-v1.2.0`, 2026-11-25, `reterminal_sticky_1_2_0.bin` with SHA256SUMS). Add it as the concrete
"going back" path in README ("Going back"), the release notes and the notice text of 2; keep Sticky Playground as the
browser alternative.

## Records

- `docs/decisions.md`: D47 (RTC clear at boot) and D48 (SSD2677 notice), each with its reason.
- `docs/plan.md` progress log: what was done, what is not yet checked on the device.
- `targets/sticky/main/bsp/board.h` pin comments may note GPIO9 (USB power sense, 5.1k/5.1k divider), GPIO11 (SD card
  detect, low = card), GPIO7 (IMU INT1 shared with the fuel gauge GPOUT) as unused — optional.
