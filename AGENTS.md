# AGENTS.md — shared rules for agents (read before coding or planning)

> Detail lives in `docs/`; this file holds only rules used on every task.

## 1. Project in one line

**Inkpulse**: **e-ink games in classic genres, with their own levels, art and sounds**, in one firmware (more may follow; ports to other e-ink platforms are possible) — today INKPULSE (brick-breaker), STARFALL (tap-only missile defence, D31–D32) and INKWELL (tilt maze, D44) — for the Seeed reTerminal Sticky 3.97″ (E1005: ESP32-S3, 800×480 SSD1677 e-paper drawn as logical 400×240 1bpp, GT911 touch, passive buzzer). Its purpose is to show that e-paper can give a smooth, game-speed experience, using a display driver that drives each changed pixel on its own (per-pixel scans, "mode B").

## 2. Current state

- **Stage**: all plan phases done (0–1 driver measured and banded scans; 2–3 the games, demo players and start screen). Three games in one firmware, each built and checked on the device: INKPULSE (50 stages, plan §12), STARFALL (plan §13), INKWELL (tilt maze, plan §14–15; its stages 11–30 not yet played on the device). Release 1.0.0 with all three (D45) is packaged but not yet tagged or published, pending its device check. Status and decisions: [docs/plan.md](docs/plan.md) §10 progress log.
- Moving status belongs in `docs/plan.md` (or a TODO.md once work starts), not here.

## 3. Fixed rules for code and design

- **Original game only**: own name, levels, art and sounds. No recreation of Arkanoid or any other specific game — no names, characters, level layouts, art or music from it.
- **Seam**: game logic in `src/` (`src/game/` INKPULSE, `src/starfall/` STARFALL, `src/inkwell/` INKWELL) is plain C with no target headers (no ESP-IDF, no SDL) and must build on the PC. Target code lives only in `targets/` (sticky, pc). Panel policy stays inside the display backend.
- **Language and tools**: C only. ESP-IDF (`idf.py`) for the device, CMake + SDL for the PC. No PlatformIO or Arduino.
- **Display**: linear 1bpp framebuffer; the game calls `present(fb, dirty_rects)` and never waits on the panel. Physics runs on a fixed tick, decoupled from refresh.
- **Panel safety** (custom waveforms can damage the panel; long-term effect unknown): never send `0x30` (OTP program); waveforms only via `0x32` (volatile); no voltage changes; keep the safety full refresh — defer it to game breaks, never disable it. During play, clean with the factory full refresh at breaks, not the idle wash: washing the same rows over and over left permanent marks on this kind of panel (see `targets/sticky/main/bsp/README.md`).
- **External libraries**: permissive licenses only (MIT, Apache-2.0, BSD, zlib). No GPL, LGPL, AGPL or MPL. Ask before adding any dependency.

## 4. Do not

- Don't flash the device without a full flash backup (see CLAUDE.md, "Flashing and serial logs").
- Don't erase NVS or flash regions outside this app's partition table without asking (machine-specific constraints: CLAUDE.local.md).

## 5. Workflow for a feature (avoid duplication and over-engineering)

1. **Check the basis** — the plan section and the decisions it cites.
2. **Look for existing code** in this repo. Reuse before writing.
3. **Minimal implementation** — only what the current phase needs.
4. **Verify** — PC build + unit tests; for display timing, measure on the device (the driver's `epd:` diagnostics line) and photograph ghosting. Bugs get a regression test first.

**Recurring bug patterns** (guard with tests where they apply):
- Error paths: never drop an error code; a failed operation leaves state unchanged.
- Bounds: 0, max, max+1; count × size overflow; collisions at screen edges and corners.
- Incremental state: an incremental result must equal a from-scratch computation (the fake-chip tests in `test_epd_scan.c` are the model).
- Geometry: use the width/height actually drawn; when you fix a bug, grep for copies of it.

**Working practice**:
- Read only the lines you need — `grep -n` first, then read that range. Batch several greps in one call.
- `git add` by file name — never `-A` or `.`.
- Never bypass hooks with `--no-verify`; fix the cause.
- Commit each finished unit of work, split into sensible commits (user, 2026-11-21) — e.g. a merge, a core feature, the device wiring and the docs as separate commits; each commit builds and passes the PC tests. Push only when the user asks (remote `origin`: github.com/oranke101/inkpulse, private until launch).

**Expert persona review for plans** — imagine the world's leading experts on the topic, record their opinions, agreements, disagreements and the resulting changes in a section of the plan.

## 6. Document map

- `docs/decisions.md` — every decision so far with its reason (read first in a new session).
- `docs/plan.md` — feasibility findings, design, phases, progress log with measurements.
- `docs/handover/` (only while a handover is pending) — handover prompts for the next session, deleted when that work is done. `docs/mockups/` — design mockups.
- `README.md` — public overview, build and flash instructions; keep it in step with the code.
- `targets/sticky/main/bsp/README.md` — the display, touch and board driver: refresh modes, policy, game mode, banded scans. Board pins: `bsp/board.h`.

## 7. Documents and conversation

- **One fact in one place** — link instead of copying.
- When finishing a task, update only: the plan (or TODO) status, and any decision with its reason.
