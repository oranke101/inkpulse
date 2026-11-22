# Handover: a second game, missile defence, on the Sticky

Paste everything below the line into a new Claude Code session started in this repo's folder. Delete this file once the
work is done (AGENTS.md §6).

---

Build a second original game for the Seeed reTerminal Sticky E1005 in this repo: a **tap-only missile-defence game**.
The purpose is a fun demo of what this e-ink device can do. The screen should look busy and alive (many things moving,
blasts and trails), there should be no flashing during a wave, and a tap should get a beep at once and something
visible within about 0.1 s. BREAKER (the brick-breaker already in this repo) proved the display driver. This game
should show it off in a different way: many small movers at once, instead of one ball and a paddle.

Work through to the end without asking about naming, theme, art or tuning; choose these yourself and record them.
Stop and ask only before flashing the device (and for anything AGENTS.md or CLAUDE.md says to ask about).

## 1. Read first (in this order)

- `AGENTS.md` and `CLAUDE.md`: rules. The ones that bite here: original game only, the `src/` ↔ `targets/` seam, panel
  safety, commit per unit, ask before every flash, device tests one step at a time.
- `docs/decisions.md`: all decisions. Most relevant here: D5 (automated device tests), D8–D11 (game-mode policy,
  cleaning only at natural stops, banded scans, scan shape 2 × 6), D12 (hint after a full refresh), D16 and D27 (demo
  player and start menu), D29 (one sound table), D30 (black→white is the weaker direction).
- `docs/how-it-works.md`: how per-pixel scans work and what a moving object costs.
- `docs/plan.md`: §1 (timings), §3 (banded scans), §4 (game mode, scan shape), §5 (motion and visual limits), §6–7 (touch and buzzer), §10 (measurements,
  especially the "Scans write only the driven bytes" entry).
- `targets/sticky/main/bsp/README.md`: refresh modes, game mode, banded scans (runs, merging, the 8-run limit).

## 2. Reuse, don't copy

| Need | Existing code |
|---|---|
| Display and touch API | `src/hal/display.h`, `src/hal/touch.h`, `src/hal/hal.h` |
| 1bpp framebuffer, text, dirty rectangles | `src/game/fb.c/.h` (has rects and text only, no lines or circles) |
| Device app skeleton: frame loop, dirty rectangles → present, game mode, scan shape, cleaning at stops, hint after a full refresh, menu with timeout, demo, power-off, `epd:` log | `targets/sticky/main/game_app.c` (model the new app on it) |
| Shared device helpers | `targets/sticky/main/common.c/.h` (`GAME_SCAN_FRAMES/PULSES`, buttons, power button), `main.c` (app selection), `main_internal.h` |
| Buzzer | `targets/sticky/main/buzzer.c/.h` (note queue, duty = loudness) |
| Event → sound table pattern | `src/game/sfx.c/.h` (jingles vs blips) |
| When to clean | `targets/sticky/main/clean_rule.h` + `tests/test_clean_rule.c` |
| Display driver | `targets/sticky/main/bsp/` (**do not change it** for this work) |
| PC frontend, e-ink simulator, headless tool | `targets/pc/main.c`, `targets/pc/eink_sim.c/.h`, `targets/pc/headless.c`, `targets/pc/pc_io.c` |
| Scan cost model (pure C, already built on the PC) | `targets/sticky/main/bsp/epd_scan.c/.h` (used by `tests/test_epd_scan.c`) |
| Tests | Unity in `third_party/unity/`; patterns in `tests/test_game_*.c` and `tests/test_game_util.c` |
| Build wiring | root `CMakeLists.txt`, `src/game/CMakeLists.txt`, `tests/CMakeLists.txt`, `targets/pc/CMakeLists.txt`, `targets/sticky/main/CMakeLists.txt` (`BREAKER_APP` values) |
| Serial logs | `tools/serial_logger.py`, `tools/showlog.py` |

Layout: put the new core in `src/<name>/` next to `src/game/` (plain C11, no target headers, fixed 200 Hz tick,
fixed-point maths, no floats, seeded RNG), with its own CMake library and tests. Add `fb_line` and `fb_circle` (an
outline ring) to `src/game/fb.c` rather than a copy, with bounds tests (0, max, max+1, lines and rings clipped at every
screen edge and corner). The device app is `targets/sticky/main/<name>_app.c`. The PC needs a way to play it with SDL
and the e-ink simulator, and a headless mode. The BREAKER game, its diagnostic apps and all existing tests must keep
passing unchanged.

**One firmware, both games.** The goal is a single flash that holds BREAKER and the new game, so nobody has to reflash
to switch. The app partition is 2 MB (`targets/sticky/partitions.csv`) and today's firmware is about 300 KB, so both
cores fit. Check the size after building.
- `-DBREAKER_APP=game` becomes the combined firmware. Its start screen picks the game and PLAY or DEMO for each, for
  example four touch areas, with UP/DOWN to step through them. It replaces the current PLAY / DEMO menu (D27, update
  it). A separate `-DBREAKER_APP=<name>` value that goes straight into the new game is fine for development, the way
  `demo` and `tour` do for BREAKER.
- **Attract mode:** with no choice before the menu timeout, the demos of the two games take turns (for example a few
  waves, then a few BREAKER stages, then back), with a full refresh at each switch. A device left alone then shows both.
- Leaving a game: a natural stop (game over, or pause and then a button) returns to the start screen. Holding power
  still switches off.
- Split `game_app.c` so the code both games use (frame loop, dirty rectangles, cleaning, hint after a full refresh,
  power-off, `epd:` log, sound playback) lives in one place, and each game supplies only its own step, render, input
  and sound. Do this as its own commit, behaviour unchanged for BREAKER, before adding the new game.
- Each game keeps its own state. Free the old game's state, or keep both statically allocated, when switching. Check
  RAM use in the build output.

## 3. The game (describe it in your own words in the plan; take nothing from any existing game)

Genre mechanics only:
- Hostile missiles fall from the top as lines that grow towards a few ground targets along the bottom (your own theme:
  towns, domes, whatever fits).
- The player **taps a point**. An interceptor flies from a launcher to that point and bursts into an expanding ring.
  Anything inside the ring is destroyed, and a destroyed missile can set off its own burst (chain reactions look great).
- The game comes in waves. Later waves are faster, have more missiles, and add a few new behaviours of your choice (for
  example splitting warheads or a slow bomber that crosses the screen).
- Between waves there is a short bonus count for surviving targets and unused ammo. That pause is the natural stop
  where the panel gets its clean. The game is over when every target is lost.
- Controls are **tap only**: a tap fires, and UP/DOWN do pause and menu as in BREAKER. Beep on touch-down, before
  anything is drawn.

Your own name, theme, art, sounds and wave design. Record the name choice as a decision.

## 4. Panel rules for this genre (the core of the design; check each on the PC)

- **Things that stay drawn are free; erasing costs.** A growing line only drives its new head pixels. Erasing a long
  line all at once is a large black→white change (the weak direction, D30). Erase destroyed trails gradually from the
  tail (it can look like smoke thinning), or leave them until the wave-end clean. Choose by measurement.
- **Scan runs are rectangles.** Each run covers a band of rows as wide as the union of their changed byte spans, with
  at most 8 runs and merging beyond that (bsp README, "Banded scans"). So a long diagonal change costs its bounding box,
  and many scattered movers merge into big rectangles. Cap how many objects are alive at once (incoming, interceptors,
  bursts), and size the caps from measurements.
- **Bursts are the expensive part.** Use rings (outlines), not filled discs. Keep them short-lived and limit how many
  can be live at once.
- **Motion limit.** An object stays dark only if it sits on a pixel long enough (plan §5, the comment in
  `src/game/game.h`). Fast interceptors will be faint. That is fine if their trail stays and fills in, but check that
  the crosshair and the ring read clearly.
- **Static art is free.** Ground, targets and an optional sparse sky pattern (≤ 4 % ink, D20) cost nothing while they
  don't change.
- **Cleaning.** One factory full refresh at every natural stop (wave end, pause, game over) via `clean_rule.h`, never
  during a wave. Keep a wave well under the 8-minute rule. Show the "tap to start" hint only after the full refresh
  (D12).
- **Measure honestly.** The e-ink simulator takes the scan rate as an input, so it can't tell you the rate. On the PC,
  budget each frame by running the frames through `epd_scan` (rows and bytes per scan, number of runs) and by counting
  dirty rectangles. The real scans/s comes only from the device's `epd:` log line. Target: at the busiest point of a
  late wave, stay near the scan rate the BREAKER demo reached (plan §10).

## 5. Sound (one passive buzzer, one square-wave voice)

Use a table with the same pattern as `src/game/sfx.c`: blips for launch, burst and tap, which never cut a jingle, and
jingles for a wave starting, a target lost, a wave cleared, the bonus count ticks and game over. The buzzer is loudest at
4–5 kHz and the note queue holds a few notes. Fake noise for blasts with quick random-pitch notes or falling sweeps.

## 6. Demo mode (the main way people will see it)

A computer player in the core, on the model of `src/game/demo.c`: it picks the most threatening missile and aims ahead
of it given the interceptor's speed and the ring's size. It should be good but not perfect, so targets sometimes fall
and waves vary. It is started from the combined start screen and takes part in the attract mode (§2). A test
must show that the demo plays many waves without crashing and loses only sometimes.

## 7. Process

1. Write the design as a new section of `docs/plan.md`, with the expert persona review (AGENTS.md §5): e-paper engineer,
   arcade game designer, embedded C reviewer. Add decisions to `docs/decisions.md`. One of them records that the repo
   now holds a second game, which changes AGENTS.md §1, so update §1 and §2 too.
2. Implement in small commits, each building and passing the PC tests: fb primitives, core rules, rendering, sounds,
   demo player, PC frontend and headless stats, shared device loop split out of `game_app.c`, combined start screen and attract mode, docs. Bugs get a regression test first. Don't hide exit
   codes with `tail`/`head`.
3. Tune on the PC with the headless tool and the `epd_scan` budget until the busiest wave stays within budget. Report
   the numbers.
4. Build the combined firmware (`idf.py -C targets/sticky -B build-sticky -DBREAKER_APP=game build`), check its size
   against the 2 MB partition, and make sure the other `BREAKER_APP` values still build. Then **stop and ask before
   flashing** (CLAUDE.md "Flashing and serial logs":
   identify the board, start the serial logger first, confirm which build).
5. Device check, automated as far as possible (D5): the firmware logs `epd:` lines and the game's own load (objects
   alive, runs and bytes per scan) during a late wave. Ask the user only for what logs can't show: does it look dynamic,
   do trails or rings leave grey after a wave, one photo after a long wave. Guide them one step at a time.
6. Afterwards, flash the normal build back if you flashed a diagnostic build, update `README.md` (the second game,
   build and play instructions), add a progress entry to `docs/plan.md`, and delete this handover file.

Done when one firmware on the device offers both games and both demos (attract mode included), the new game runs with no flashing during waves, the measured scan rate and photos are
recorded in the plan, and all PC tests pass.
