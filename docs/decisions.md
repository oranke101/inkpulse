# Decisions

> One line of decision + why, newest last. Design, progress, measurements and photos are in [plan.md](plan.md) §10; this file is the short list a new session reads first.

## Project and process

- **D1 — Standalone ESP-IDF app in this repo; display/touch/board driver in `targets/sticky/main/bsp/`** (2026-11-20). What the driver does is described in that folder's README. The driver is part of this repo and published with it (D28).
- **D2 — Original game only** (2026-11-20). Brick-breaker genre mechanics are fine (multi-ball, paddle size, shooting); no names, level layouts, art, letter capsules or music from any existing game. Working title `BREAKER`; the final name is open (D28).
- **D3 — Full flash backup before any flash** (2026-11-20). A full 32 MB image is kept outside the repo, verify-flash passed; restore with `esptool -p <port> -b 460800 write-flash 0 <file>`. Whole-flash reads over the CH343 USB-UART fail with serial noise — read in 1 MB chunks with retries.
- **D4 — Ask before every flash** (2026-11-21): the device is also used for other experiments. Build first, ask, flash only after a yes in that turn — also for variants of approved firmware.
- **D5 — Device tests are automated by the firmware** (2026-11-21): the firmware times checkpoints, freezes, shows a number and beeps; the tester only photographs and presses one button. Model: `-DINKPULSE_APP=gaps`/`shapes` in `targets/sticky/main/soak.c`.
- **D6 — Commit each finished unit of work in sensible separate commits** (2026-11-21). Each commit builds and passes the PC tests. AGENTS.md §5.
- **D7 — Docs, code comments and commit messages are English** (2026-11-21).

## Display driver (all measured on one E1005)

- **D8 — Refresh-policy "game mode"** (2026-11-20): no factory PART for big changes, no idle wash, no 200-accept FULL (plan §2). Why: the stock policy froze the soak ~half the time (280 PARTs in 5.8 min) and flashed every ~35 s. The wash is avoided because earlier tests showed that repeatedly washing the same rows left permanent marks; the factory FULL is DC-balanced. Off = stock behavior bit for bit.
- **D9 — Clean only at natural stops; no forced breaks during play** (2026-11-21). Gap test: 1, 2, 4, 8 min without any FULL showed no ghosting. So: one FULL when ball lost / level clear / pause / game over begins; the core's 20 s auto break is off on the device and the PC (run-time `auto_break_s = 0`); the app asks for a break at 8 min, and cleans again while a stop lasts 8 min (`clean_rule.h`); the driver's backstop FULL is time-based, 10 min after the last clean (accept-based would fire sooner as scans got faster). A requested break waits at most 10 s for all balls to move up.
- **D10 — Banded scans** (2026-11-21): a scan writes only rows with live counters ∪ rows driven in the last scan (≤ 8 runs), not one window growing from bricks to paddle. 202 → 29 rows/scan, ~7.8 → ~18 scans/s, full dark 523 → 257 ms. Plane swap left on; disabling it via 0x37 rejected (only partly probed, must be re-sent after every reset). Independent review: no blocker.
- **D11 — Scan shape 2 frames × 6 pulses for the game** (2026-11-21, chosen after an automated A/B): 2×4 left faint grey where black turned white once pulses came closer together; 2×6 clean at ~17.8 scans/s, full dark ~0.39 s. Equal pulse counts both ways (DC balance) for a settled change; a pixel reversed mid-drive gets a full budget (D30). The driver's default stays 2×4. `GAME_SCAN_FRAMES/PULSES` in `common.h`.
- **D12 — "TAP TO …" hint appears after a stop's FULL** (2026-11-21): the driver's first update after a FULL is a slow factory refresh (~0.5 s); drawing the hint absorbs it while the game waits, so launch is not delayed. Placed above the centre message box (it overlapped below it, IMG_4074).

## Game

- **D13 — Power-ups** (2026-11-21): split (≤ 3 balls; a life is lost only with the last), wide/narrow paddle (84/36 px for 15 s of play), shooter (10 s). Drop p = 1/8 per destroyed brick, ≤ 2 falling, octagon-framed icons, no letters. Effects pause during breaks and reset on ball lost / level clear / game over. HUD shows effect icons only (no countdown or blinking on e-paper).
- **D14 — Shots 4×14 px at 70 px/s** (2026-11-21: 6×24 looked too big). Simulator: mean ink 38 % vs 42 % for the 12 px ball at 50 px/s.
- **D15 — Speed creep** (2026-11-21, arcade-like): +2 px/s every 6 paddle hits up to 75 px/s (cap kept so the ball stays dark); a new serve restarts from the level speed. Demo: +3 px/s every 3 hits (to make it noticeable).
- **D16 — Unattended demo** (2026-11-21: playing every stage by hand is too much for a showcase): `-DINKPULSE_APP=demo`, computer player `src/game/demo.c` (landing prediction; meets the ball with the paddle's left/middle/right part in turn; after 15 s without a brick hit it bounces towards the remaining bricks; catches items; with the shooter, stands under the nearest column with bricks and fires only when a brick is above a lane). Items p = 1/2 and in turn so every item shows.
- **D17 — 50 stages, designed in a separate session** (2026-11-21): D18–D26.

## Stages (2026-11-21, design and measurements in [plan.md](plan.md) §12)

- **D18 — Grid 10 × 7** One more row for picture layouts; the 7th row ends at y 133, message box moved to y 162, device hint to y 140.
- **D19 — New bricks: three-hit, unbreakable, item brick** (an exploding brick was considered and not chosen). Looks: hollow / solid / solid with a white ring / hatched / hollow with a block. An item brick drops whenever an item slot is free and it is not the stage's last brick.
- **D20 — Backgrounds: 16 × 16 tiles, at most 10 of 256 px of ink (4 %)**. Eight patterns; the mockup's diagonal, waves and masonry (4.7 % raw, not the 3.9 % the mockup printed) were thinned. No pattern in the paddle band and below (most-driven rows); 2 px white margin around bricks, balls, items, shots and the message box.
- **D21 — 5 zones × 10 stages, numbers only on screen** Zone = pattern + layout style + one new element; stage 5 of a zone has no pattern, stage 10 has a pattern of its own. Start speed per zone 50, 52, 55, 57, 60 px/s; the creep (D15) and the 75 px/s cap stay.
- **D22 — After stage 50: "ALL CLEAR", then lap 2** Score and lives carry over; each lap adds 5 px/s to the start speed, capped at 70; the HUD shows lap-stage (`2-07`). The demo goes on by itself.
- **D23 — Unbreakable bricks are roofs, posts and side walls only** (2026-11-21, from measurements): no brick above an unbreakable one in its column, none in a one-column slot between posts. Why: with the e-ink ball (~6 s per hit) such bricks took the demo player 4–8 minutes each. Enforced by `test_stage_data`.
- **D24 — Hits per stage 16–42** (the plan first said up to ~45): the demo needs 151 s per stage on average, 2.1 h for all 50.
- **D25 — Demo player aims at one brick when stalled and plays off the side wall when the paddle is clamped** (found by the new "demo clears every stage" test, stages 8 and 46).
- **D26 — All eight background patterns stay** (2026-11-21, device check): none left grey trails after 120 s of play without a full refresh (IMG_4107–4115). The slower scans in busy scenes come from the number of moving objects, with or without a pattern.
- **D27 — One firmware with a start menu: PLAY or DEMO** (2026-11-21; replaced by D32). `-DINKPULSE_APP=game` shows the menu (touch a half, or UP = play / DOWN = demo; no choice for 30 s starts the demo — so an unattended device still shows the demo). The demo's settings (items 1/2 and in turn, faster creep) became run-time tuning in the core (`game_tuning_t`) instead of build flags.

## Publishing and code layout

- **D28 — Publish this repo on GitHub, MIT license, under a "breaker" name** (2026-11-21; the name replaced by D36). The driver files in `targets/sticky/main/bsp/` are published with it. The repo name comes from the "breaker" family, not the checkout folder's name. Device identifiers, local paths and backup hashes were removed from the docs.
- **D36 — The project is named Inkpulse** (2026-11-23, user). "Sticky" is Seeed's product name (a repo named after it can read as an official Seeed app), the collection will grow past two games, and ports to other e-ink platforms are possible; the name points at what is special — every changed pixel gets its own pulses. "E Ink" (a trademark) stays out of the name. The build flag is `INKPULSE_APP`, the firmware `inkpulse.bin`; the games keep their names (BREAKER, STARFALL) and `targets/sticky/` stays the Sticky port.
- **D29 — One sound table for both targets** (2026-11-21, refactor): `src/game/sfx.c` maps events to notes; the device buzzer and the PC audio play it (they had drifted apart). Rendering moved to `src/game/game_render.c`; `test_game.c` was split into one executable per topic.

- **D30 — Reversed pixels keep a full budget (exact balance tried and rejected)** (2026-11-21): giving a pixel that reverses while still driven only the pulses it already received (`budget − counter`) balanced black and white pulses exactly and cut driven pixels per scan by ~25 % on the PC, but on the device it left visible grey trails behind the ball and paddle (user: "worse"). Black → white is the weaker direction on this panel, so k white pulses do not undo k black ones. The full budget the other way stays; the resulting one-sided excess (PC replay: mean ~7 pulses per pixel between cleans) is cleared by the factory full refresh at every stop. A middle ground (exact return toward black, full budget toward white) is untested.

## STARFALL, the second game (design in [plan.md](plan.md) §13)

- **D31 — A second original game, STARFALL: tap-only missile defence on a moon colony** (2026-11-22). Meteors fall as trails onto six domes and two flak towers; a tap sends a shell that bursts into a stepped ring; destroyed meteors burst too (chains); waves add speed, splitting meteors and a drifter. Why a second game: BREAKER shows one ball and a paddle; this shows many small movers at once. Name and theme chosen for this repo (no existing game's names, art, sounds or wave design). The repo now holds two games (AGENTS.md §1).
- **D32 — One firmware, both games: start screen + attract mode** (2026-11-22, replaces D27's PLAY / DEMO menu). `-DINKPULSE_APP=game` shows a 2 × 2 start screen (BREAKER / STARFALL × PLAY / DEMO; touch a box, or UP = next, DOWN = start). No choice in 30 s: the two demos take turns, 3 min each, switching at the next natural stop with one full refresh; any tap or button returns to the start screen. In play, pause + DOWN or a tap at GAME OVER returns too. `starfall` builds straight into the STARFALL demo. The device loop both games use is `app_loop.c`; each game supplies its own ops.
- **D33 — STARFALL shells show only their head** (2026-11-22, measured with the scan-budget model, plan §13): the dotted trail made scans ~2.7× bigger (a fast shell keeps a tall diagonal driven, widening every band it crosses). Without it the late waves model at ~20 scans/s.
- **D34 — The STARFALL demo player is deliberately fallible** (2026-11-22, user after the device check: "too good"; a viewer should see meteors reach the middle and sometimes a dome fall). Each meteor must pass a height of its own (rows 70–150) before the demo fires, one in 14 is never fired at, one shot in four aims 16 px off: ~6–7 waves per game, a dome lost about every two to three early waves.

- **D35 — The start screen runs in game mode, from the first one after boot** (2026-11-22, device log `wash 3/idle 3` on the first start screen). In normal mode each UP press was a DU of the highlight's rows followed by an idle wash of the same rows — the repeated-wash pattern that left permanent marks (`targets/sticky/main/bsp/README.md`). Later start screens already ran in game mode (left on by the game loop) and looked clean on the device, so every start screen now does: the highlight is drawn by scans, no wash, the screen's own FULL (boot or requested) is kept, and the game-mode backstop covers a start screen left up for 10 minutes.

## Open (not decided)

- Stage looks after the device check (plan §12 progress): motif fragments next to objects on diamonds/chevrons, the masonry tile reading as dotted lines, the three-hit brick's look not yet seen on the device; whether patterns lengthen the time to full dark (needs a controlled A/B); a faster speed curve (the 50→60 px/s curve makes a stage 151 s on average).
- STARFALL's busiest late waves (wave 9 before a game over: ~13 scans/s, tap → visible median 133 ms, plan §13) are slower than the BREAKER demo (~19); caps on falling meteors did not help in the model; fewer splits or rings in late waves would be the next lever.
- The game's name; whether items should look less elongated (the octagon frame is 24×18).
