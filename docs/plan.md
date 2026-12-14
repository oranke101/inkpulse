# Plan: Inkpulse — original e-ink games at game speed on the Seeed reTerminal Sticky (E1005)

Goal: show that an e-paper display can give a smooth, watchable game — a ball and paddle moving at ~18 scans/s with no flashing during play — with **original** games (own names, levels, art, sounds): first the brick-breaker INKPULSE, then STARFALL (§13) and INKWELL (§14–15). The display driver drives each pixel individually (per-pixel scans; "mode B" in the code) instead of refreshing the whole panel; this document records the driver approach, the measurements, the game design and the progress log. Decisions with reasons: [decisions.md](decisions.md).

Labels: [measured] = measured on the device, [est.] = arithmetic, [untested] = nobody tried.

## 1. Driver facts

Source: `targets/sticky/main/bsp/` (its README describes the modes, the policy and game mode).

- Mode B: per-pixel drive, default shape 2 frames × 4 pulses. Activation 40.1 ms [measured]. Small sparse updates: first ink median 79 ms, full dark ~242 ms [measured]. The panel's stock fast mode (DU) takes 183 ms [measured].
- Each scan writes row bands of both planes at 10 MHz SPI. ~0.32 ms per logical row (logical 400×240, panel 2×) [est.]; full screen, both planes, 79.7 ms [measured].
- Presents coalesce in a shadow buffer; only pixels whose target changed are re-armed. Presenting often does not restart counters on unchanged pixels.
- A pixel reaches full black only after all its pulses (4 in the default shape, 6 in the game's). Black→white is the weaker direction.
- The first driver version wrote one window that only grew within a batch (active rows ∪ rows written before), so a continuously moving ball made it ratchet out to every row the ball and paddle had touched: ~105 ms per scan, ~8 scans/s, full dark ~0.5 s [measured later: 7.8 scans/s, 523 ms]. §3 replaces it.

## 2. Refresh policy

The driver's stock policy (`epd_policy.c`) is built for sparse, occasional updates and does not suit a game:

1. **"Big" rule:** a coalesced batch spanning ≥ half the height triggers a factory partial refresh (PART, ~0.5–0.64 s incl. reset and two-plane rewrite) and cancels the scan. Ball near the bricks plus paddle at the bottom triggers it constantly.
2. **Safety FULL:** every 200 accepted updates forces a factory full refresh (FULL, 1.7 s) — about every 20–35 s of play.
3. **Idle wash:** after 1.5 s without presents the touched rows are re-driven with the factory waveform. Earlier tests on this panel showed that washing the same rows over and over left permanent marks that even a FULL did not remove, so washes are kept out of play.
4. After any FULL the next update is a factory PART (~0.5 s), so a FULL costs ~2.2 s end to end.

**Game mode** (`epd_policy_set_game`, decision D8): no big-PART rule, no idle wash, no 200-accept FULL. Cleaning is a FULL requested by the app at natural stops only (ball lost, level clear, pause, game over); a time-based backstop FULL fires 10 min after the last clean (`EPD_GAME_SAFETY_MS`) in case the app never asks. Why time-based: the accept rate follows the scan rate, so an accept count would fire much sooner once scans got faster. Erase marks persist until a wash or FULL; they do not fade on their own. Panel safety rules: never send `0x30` (OTP program), waveforms only through `0x32` (volatile), no voltage changes, never disable the safety FULL.

## 3. Banded scans

- Non-driven pixels are written RED = BW = 1, which a plane swap leaves unchanged. So a scan only has to rewrite rows driven in this scan or the previous one — the swap can stay on.
- The driver tracks those rows per scan and writes them as separate row runs (≤ 8; e.g. ball band + paddle band) before one activation. A separate cumulative union keeps the end-of-batch sync (both planes back to the image).
- Result on the device [measured, 2026-11-21]: rows written per scan avg 29 (was 202), ~18.4 scans/s (was ~7.8), full dark 257 ms (was 523 ms); see the progress log.
- Fake-chip tests (`tests/test_epd_scan.c`) hold the invariant "no RED≠BW pixel outside the rows written" after swaps with multiple runs.
- Not used: `0x37` F[6]=0 (swap off) — only partly probed, would have to be re-sent after every reset; X-windowing via `0x44` saves < 5 ms once bands are narrow.

## 4. Game-mode policy and scan shape

- Policy: §2. Scan shape for the game: **2 frames × 6 pulses** (D11, measured in the progress log): no grey where black turns white, ~17.8 scans/s, full dark ~0.39 s.
- Fixed-tick physics, decoupled from the display; the game presents only changed rectangles at roughly the scan cadence and never waits on the panel.
- A scan timeout silently drops the driver to mode A; the apps log the real mode and measured stats.

## 5. Visuals and tuning

- A ball that leaves a pixel before all its pulses arrived leaves it grey. Without banding (8–9 scans/s) a 6 px ball faster than ~1.5 px/scan is always grey — banding is a prerequisite for a watchable game.
- Ball 12 px, 50 px/s start speed, cap 75 px/s (D15); the PC simulator (`targets/pc/eink_sim.h`, `inkpulse_headless sweep`) predicts the ball's mean ink; details in the comment in `src/game/game.h`.
- Expect faint erase marks behind the ball and paddle until the next FULL; the gap test (§10) found none after 8 min of play.
- Static backgrounds cost no scan time; denser patterns raise the grey-trail risk where the ball passes, so ≤ 4 % ink (§12).

## 6. Inputs

- Touch drag for the paddle (GT911 at 0x5D; reports every 10 ms, reads throttled to 20 ms, `BOARD_TOUCH_POLL_MS`); a tap launches, resumes or restarts.
- Buttons: UP GPIO5 = tap in a game / next on the start screen, DOWN GPIO6 = pause / start (D32). Power GPIO4: long press powers off.
- Accelerometer at 0x6A (LSM6DS3TR-C): tilt moves the INKPULSE paddle (§14).

## 7. Buzzer

- Passive buzzer on GPIO48, LEDC square wave driven directly with a small note queue (`targets/sticky/main/buzzer.c`): 10-bit duty, XTAL clock, pin low when idle. Loudest at 4–5 kHz [measured]; duty 50 % → 3 % for volume.
- One event→note table for device and PC (`src/game/sfx.c`, D29): paddle ~2.6 kHz 20 ms; bricks 3.5–5 kHz by row; walls ~2 kHz; life lost falling sweep; level clear rising arpeggio.

## 8. Standalone app

ESP-IDF app in `targets/sticky/`; game logic in `src/` is plain C and also builds on the PC with SDL (`targets/pc/`). The driver, board init and touch code are in `targets/sticky/main/bsp/`. One firmware per `-DINKPULSE_APP=` value: `game` (the three games with a start screen), `demo`, `starfall`, `tour`, `soak`, `gaps`, `shapes`, `load`, `bringup` (list: `targets/sticky/main/CMakeLists.txt`).

- Keep `CONFIG_FREERTOS_HZ=1000` and PSRAM enabled; keep game tasks off core 1 / priority 5 (refresh task).
- Bring-up order (`board_init.c`): power latch GPIO45 high then GPIO46 low→high; GPIO47 peripheral power (else BUSY is dead); GPIO10 SD power (else the panel is unresponsive); card CS GPIO8 high (else the card sees display traffic); charger /CE GPIO39 low; buzzer GPIO48 low; display CS by hand; a factory FULL before the first custom update. Units with an SSD2677 controller get no custom LUT, so no scan mode.
- Power off: long press GPIO4 → `hold_pins` → `board_power_cut`.

## 9. Flashing

- `targets/sticky/partitions.csv` (nvs, phy_init, factory app 0x10000–0x210000) replaces whatever the device ran before. Keep a full 32 MB `esptool read_flash` backup outside the repo before the first flash (D3). Whole-flash reads over the CH343 USB-UART fail with serial noise; read in 1 MB chunks with retries, then `verify-flash`.
- Ask before every flash (D4).

## 10. Phases and progress log

Phases: **0** measure before game code; **1** make it watchable (game-mode policy §2 + banded scans §3, with fake-chip tests; target ~18–20 scans/s); **2** the game (physics, stages, touch, buzzer, cleaning at stops, power-off); **3** demo polish (start menu, demo player). Stretch: `0x37` swap-off, a 1-frame × 8-pulse shape, IMU tilt.

### Progress log

- **2026-11-20 — Scaffold:** driver, board and touch code in `targets/sticky/main/bsp/`; its `test_epd_scan`/`test_epd_policy` pass on the PC; `idf.py -C targets/sticky -B build-sticky build` clean.
- **2026-11-20 — Flash backup:** full 32 MB image stored outside the repo, verify-flash passed. Whole-flash reads failed twice with serial noise; 1 MB chunks with retries worked.
- **2026-11-20 — Bring-up passed:** SSD1677, mode B, orientation correct, GT911 at 0x5D, UP/DOWN beeps, power-off cuts power on battery, power button boots on battery.
  - Touch-drag of a 12 px square, 11.8 s [measured]: 406 presents → 199 accepts, 209 scans (~17.7 scans/s), band avg 18.6 rows, scan busy 40.1 ms, first ink median/p95 81/92 ms, full dark 222/237 ms, 0 errors. Small-object best case; the game's ball+paddle band is taller.
  - Safety FULL confirmed [measured]: fired at the 200th accept (~11 s of dragging), cancelled the scan batch, visible full-screen flash (§2 item 2).
- **2026-11-20/21 — Soak** (`-DINKPULSE_APP=soak`: 12 px ball at 50 px/s, 4×8 bricks, auto paddle; photos `IMG_4099`, `IMG_4063`–`4065`):
  - Stock policy, 5.8 min [measured]: 1906 scans, **280 factory PARTs** (one every ~1.2 s, ≈150 s frozen [est.]), 10 safety FULLs (~every 35 s), band avg 110 rows, full dark 366/449 ms. Too much flashing and freezing for a game.
  - Game mode (FULL break every 20 s), ~10 min [measured]: no PARTs, breaks shown in 2.0–2.1 s, band avg 190 rows (max 228), ~7.8 scans/s [est.], first ink 232/244 ms, **full dark ~594/616 ms**, 0 errors. The ball looked solid black.
  - Ghosting: **none visible** ~15 s after a break at ~2, 5, 7.5 and 10 min of game mode. The brick-vs-ball shade difference in IMG_4099 was lighting.
  - Conclusions: at a 20 s cadence ghosting is not the limit; the open question was how long play can go without a FULL. Speed is the limit: tall band → ~0.6 s to full dark. These numbers are the baseline for banding.
- **2026-11-21 — Automated gap test** (`-DINKPULSE_APP=gaps`: game mode from boot; after gaps of 1, 2, 4, 8 min since the last FULL the firmware freezes itself before cleaning, shows the gap number, beeps; DOWN → FULL → resume; photos `IMG_4066`–`4069`):
  - **No visible ghosting after 1, 2, 4 or 8 min without any FULL** [measured, one run, room temperature] — ball paths and the paddle row (hundreds of passes) match the background. Band avg 202 rows (max 234), full dark 523/540 ms, 0 errors.
  - Decision input (D9): clean only at natural stops (ball lost, level clear, pause), no flashes or freezes during active play; keep a deferred safety FULL.
  - Catch: an accept-based backstop of 4000 accepts is ≈ 8.5 min at ~7.8 scans/s but ≈ 3.7 min after banding (~18/s) → made time-based (10 min).
- **2026-11-21 — Banded scans on the device** (same gap test, photos `IMG_4066`–`4069` taken 08:47): rows written per scan avg 29 (max 52) vs 202; **~18.4 scans/s** vs ~7.8; first ink 96/107 ms vs 201/213; full dark **257/273 ms** vs 523/540; 0 errors; stack free 3756 B. Independent review: no blocker.
  - New: faint grey where black turned white (knocked-out bricks, paddle row), from 1 min on — not seen with the slow window. Hypothesis: the same 4 × 40 ms pulses now arrive within ~0.25 s instead of ~0.5 s, and black→white is the weaker direction. "Not really bad but nice to remove."
- **2026-11-21 — Scan shape A/B** (`-DINKPULSE_APP=shapes`, 2-min rounds from a FULL; photos `IMG_4070`–`4073`) [measured]:

  | Shape (frames × pulses) | Grey | scans/s | first ink | full dark |
  |---|---|---|---|---|
  | 2 × 4 | visible | 18.6 | 92/103 ms | 247/265 ms |
  | 2 × 5 | almost none | 18.3 | 100/110 ms | 321/344 ms |
  | 2 × 6 | none | 17.8 | 102/113 ms | 389/405 ms |
  | 3 × 4 | none | 13.2 | 138/150 ms | ~364 ms |

  - **Decided (D11): game uses 2 × 6** — `GAME_SCAN_FRAMES`/`GAME_SCAN_PULSES` in `targets/sticky/main/common.h`; soak and gap test use it too. 2 × 5 would be a faster compromise. Equal pulse counts both ways keep the DC balance.

### Phase 2 — the game on the device (2026-11-21)

- PC game core, SDL frontend and e-ink simulator merged. Device app `targets/sticky/main/game_app.c` (`-DINKPULSE_APP=game`): touch drag = paddle, tap = launch/resume/restart (fire while the shooter is active), UP = tap, DOWN = pause; only changed rectangles are presented; game mode + scan 2 × 6.
- Cleaning: one factory FULL when a natural stop begins (ball lost, level clear, pause, game over), never during play; the core's 20 s auto break is off on the device (`GAME_AUTO_BREAK_MS=0`); at 8 min without a FULL the app asks the core for a break, before the driver's 10-min backstop. A "TAP TO …" hint appears once the stop's FULL is done (~2.3 s), so the driver's slow first update after a FULL (~0.5 s) happens while waiting, not at launch. Device check: everything else good; the first hint overlapped the message box (IMG_4074) → moved above it (y 128; y 140 since the 7-row grid, §12).
- Power-ups (2026-11-21 — genre mechanics, own look: octagon-framed icons, no letters/capsules): a destroyed brick drops an item with p = 1/8 (≤ 2 falling, 24×18 px, 40 px/s): split (up to 3 balls; a life is lost only with the last ball), wide/narrow paddle (84/36 px instead of 56, 15 s of play time), shooter (10 s; each fire edge launches two shots). Shots were 6×24 px at 100 px/s (simulator: mean ink 42 %, same as the 12 px ball at 50 px/s); on the device they looked too big, so now **4×14 px at 70 px/s** (38 %). Effects reset on life lost / level clear / game over; HUD shows effect icons only (no countdown, no blinking).
  - A requested break waits for every ball to move up, but at most `GAME_BREAK_WAIT_MAX_MS` (10 s) — with three balls the natural wait was up to 55 s; now mean 3.0 s, worst 10 s (`test_game_events`).
- **Demo** (`-DINKPULSE_APP=demo`, 2026-11-21 — playing all stages by hand is too much for a showcase): computer player `src/game/demo.c` (pure C, tested on the PC), items p = 1/2 and in turn (`GAME_ITEM_ROUND_ROBIN`). First device run (IMG_4104): stuck for 6+ min with 3 balls and 3 bricks left top left — the aim changed only when every ball was moving up, which never happens with 3 balls. Fixed: the paddle meets the ball with its left part, middle, right part in turn (new zone at every paddle hit), and after 15 s without a brick hit it bounces the ball towards the remaining bricks. Regression test `test_demo_finishes_corner_bricks` (worst 8 s; a fixed-aim mutant fails it). Shooter was never caught in that run (random order) — round-robin fixes that for the demo.
- **Speed creep** (arcade-like): +2 px/s every 6 paddle hits up to 75 px/s (cap unchanged, so the ball stays dark); a new serve (ball lost / level clear) restarts from the level speed. `test_speed_creep`.
- **Backgrounds and stages (proposal, 2026-11-21):** mockups of low-density background patterns on a real frame (`docs/mockups/bg_options.png`: dots 1.3 %, crosses 1.8 %, diagonal 5.4 %, waves 4.4 %, masonry 3.9 %), with a clear halo around balls/items and nothing inside bricks. A static background costs no scan time; denser patterns raise the grey-trail risk where the ball passes, so ≤ 4 % is preferred. Proposed: stage = layout + pattern, ~12 stages in themed groups, patterns as small tiles in data. Chosen: see §12.
- **Demo shooter aim** (2026-11-21: while shooting, the demo hardly used the remaining bricks): with the shooter active and the next ball leaving time (travel + 0.4 s), the paddle stands with a shot lane under the nearest column that still has bricks, and fires only when a brick is above a lane (shots per 60 demo-minutes 72 → 56, none wasted). `test_demo_shoots_at_bricks`: bricks only in the far-right column, ball pinned to the far left — cleared by shots in every seed; a mutant without the shoot spot fails.

## 11. Risks and open questions

- Panel wear: the custom waveform was only tested indoors at ~25–30 °C; a game drives it far harder than sparse, occasional updates; long-term effect unknown (the scan-drive approach is also known from other e-paper projects, which warn the same).
- Original game: no names, layouts, art or music from any existing game.
- Open: whether patterns lengthen the time to full dark (§12 device check), a faster speed curve (decisions.md "Open").

## 12. Stage design — 50 stages (2026-11-21)

Choices are recorded as D18–D24 in [decisions.md](decisions.md); this section is the design that follows from them.

### Grid and screen layout
- Grid **10 × 7** (was 10 × 6): bricks 37 × 12 px, 2 px gaps, rows from y = 38; the 7th row ends at y = 133. 88 px stay free down to the paddle (y = 222).
- The centre message box moves from y 148 to y 162 (ends at 200; the resting ball's top is at 210). The device hint moves from y 128 to y 140 (its white box covers y 136–157).

### Brick types (layout characters)
| Char | Type | Look (1bpp, 37 × 12) | Rules |
|---|---|---|---|
| `1` | one hit | hollow, 3 px frame | as before |
| `2` | two hits | solid | becomes `1` |
| `3` | three hits | solid with a white 1 px ring inside | becomes `2` |
| `#` | unbreakable | 2 px frame, diagonal hatching inside | bounces balls, absorbs shots; no score, not counted in `bricks_left`; own event `GAME_EV_BRICK_SOLID` (it must not reset the demo's stall clock) |
| `*` | item brick | hollow with a filled 15 × 4 block in the middle | one hit; drops an item whenever one of the 2 item slots is free and it is not the stage's last brick (the stage ends there). Item type as for any drop (random; in turn in the demo) |

- State: `brick_hp` stays the hit count (0 = gone, 1–3, `GAME_BRICK_SOLID` = 255) and a per-row bit mask `brick_item` marks item bricks. Both are hashed. The rng draw order for normal bricks does not change.
- Layout rules for `#` (all checked by `test_stage_data`, each with a failing fixture): at most 8 per stage, never a full row, every cell reachable, no pocket of two or more cells behind a one-cell opening, **no brick above a `#` in the same column, and no brick in a one-column slot between `#` posts (or a post and the wall) that reach below it**. The last two came from measurements (below): a brick that cannot be hit straight from below costs minutes with the e-ink ball. So `#` are roofs, posts and side walls, never floors or narrow chimneys.

### Background patterns
- 16 × 16 px tiles in data (`src/game/bg.c`), one pattern id per stage. **Density = ink pixels of the raw tile / 256, limit 4.0 %** (the mockup's figures were lower because they were counted after cutting out bricks; its masonry is 4.7 % raw and is thinned here, diagonal and waves too).
- Patterns: none, dots, crosses, masonry, diagonal dashes, dashed waves, plus three new ones (diamonds, rain, chevrons).
- Render order: clear → pattern over the playfield rows above the paddle band → punch white holes (every live brick cell and every ball, item and shot, each grown by 2 px; the message box) → draw all objects. Punching all holes before drawing anything keeps a halo from biting into a neighbouring brick or the paddle.
- **No pattern in the paddle band and below** (from 4 px above the paddle to the bottom): those rows are driven the most, and a moving paddle would redraw pattern pixels on every move.
- The pattern is a pure function of (x, y, stage): nothing animates, and a frame equals a from-scratch render (tested).

### Zones and curve (5 zones × 10 stages; the HUD shows stage numbers only)
| Zone | Stages | Pattern | Layout style | New element | Start speed | Hits (target) |
|---|---|---|---|---|---|---|
| 1 | 1–10 | dots | simple shapes | item brick (from stage 3) | 50 px/s | 16–28 |
| 2 | 11–20 | crosses | stripes, weaves, checkers | many two-hit bricks | 52 | 26–36 |
| 3 | 21–30 | masonry | roofs, posts and walls | unbreakable bricks | 55 | 24–36 |
| 4 | 31–40 | diagonal | armoured blocks | three-hit bricks | 57 | 28–34 |
| 5 | 41–50 | waves | pictures, everything mixed | — | 60 | 26–42 |

(Hits as built. The first plan said "up to ~45"; the measured clear times below made 42 the top.) Pictures of all stages: [mockups/stages_zone1.png](mockups/stages_zone1.png) … `stages_zone5.png` (`tools/stage_sheet.c`).

- Stage 5 of each zone has no pattern (a breather); stage 10 of each zone is that zone's finale and uses one of the new patterns (10 diamonds, 20 rain, 30 chevrons, 40 rain, 50 diamonds).
- Stage 1 is the original first level (Gate), so seed-based tests keep their meaning; the other three early layouts are kept in zone 1.
- Speed: zone start speed as above (`50 + zone × 10 / 4`), the creep (D15) still adds up to 75 px/s. The cap stays 75 (D15).
- Picture stages are our own drawings (heart, tree, house, face, fish, lantern, butterfly …); nothing recognisable from an existing game.

### After stage 50
- New state `GAME_ST_WON`: message `ALL CLEAR`, quiet like game over (the device cleans the panel), event `GAME_EV_GAME_WON`. A tap starts **lap 2** at stage 1 with score and lives kept; each lap adds 5 px/s to the start speed, capped at 70 (so the creep still has room below 75). From lap 2 the HUD shows `2-07` instead of `LV 7`.
- The demo continues by itself after `GAME_DEMO_RESTART_MS`.

### Data format and API
- `src/game/stages.c`: `static const game_stage_t k_stages[]` = `{ rows[7] (10 chars each), pattern id }`. A new stage is one table entry; `game_level_count()` is the table size (50). Speed is a formula of the stage number (`game_lap_speed`), not data.
- `game_start_at(g, seed, stage)` starts a new game at a given stage (tests, PC `--stage N`, device tour).

### Tests (PC)
- Every stage: rows are 10 valid chars, ≥ 1 breakable brick, `bricks_left` = number of breakable bricks, pattern id valid, `#` count and full-row rules, and reachability: flood fill over cells that are not `#`, 4-connected, starting from the open strips above row 0 and below row 6 (the 2 px side gaps are closed to a 12 px ball); every breakable brick must be in the filled set. The checker is first run on a sealed fixture to prove it can fail.
- Every stage is cleared by the demo player within a time bound over several seeds. Lives are topped up in the harness (the demo's landing prediction ignores bricks, so it does lose balls) — a failure then means "the stage cannot be finished", not "the demo died". Worst times go into the progress log and cap the hit counts.
- Patterns: raw tile density ≤ 4 %; in play frames every playfield pixel outside the holes equals the tile; hollow brick interiors are white; the paddle band has no pattern; a frame rendered twice is identical; per-tick dirty rectangles stay ≤ 8 and small on a patterned stage.
- New bricks: three-hit sequence and score, unbreakable (bounce, no score, shots absorbed, stage clears with them left), item brick (drops when a slot is free), ending and lap 2 (score/lives kept, speed), `game_hash` covers the new state.
- Existing tests that changed, and why: `test_level_clear_advances` — "speed rises with every level" and "level 200 is capped" no longer hold (speed is per zone; there is no level above 50), replaced by the new curve's values and "never falls from stage to stage or lap to lap, start speed ≤ 70"; `count_live` skips unbreakable bricks (they are not in `bricks_left`); `test_event_spec`'s numbering check got the two appended events. Nothing else changed; `test_demo_player` still passes as it was (22 levels in 6 × 10 min).

### Device check (`-DINKPULSE_APP=tour`)
- The firmware walks through all 50 stages: stage picture (after a FULL), then the demo plays it for 5 s. On stages 1, 10, 11, 20, 21, 30, 31 and 41 (one per pattern; the first stage with each new brick type) it plays until 120 s have passed since the last full refresh — a lost ball cleans the panel, and a real stage runs ~150 s between refreshes — or until only 2 bricks are left, then freezes with `PHOTO` in the HUD, beeps twice and waits for DOWN. About 25 min in all. The tester only photographs and presses one button (D5). Ask before flashing (D4).
- What to look for in the photos: grey trails or marks where the ball crossed the pattern (compare with the pattern-free paddle band), whether the four brick looks (hollow, solid, ringed, hatched) and the item brick's block read at a glance, and the pattern's contrast against the ball. A pattern that leaves marks is replaced by `BG_NONE` in the stage table.

### Expert persona review
Imagined reviewers: an e-paper waveform engineer, an arcade level designer, an embedded test engineer.
- **E-paper engineer:** agrees with the 4 % raw-tile limit and the static pattern; asked for the paddle band to stay pattern-free (most-driven rows) → adopted. Warned that a pattern pixel uncovered behind the ball is driven white → black each pass, so trails may still show on dense tiles → the tour freezes after demo play on each pattern so trails get photographed; a pattern that leaves marks is replaced by "none" in the table (one-line change).
- **Level designer:** wanted more rows (8) for pictures; disagreed with keeping stages short. Outcome: 7 rows (keeps reaction room and the message box clear), hit counts stay moderate because a 50–75 px/s ball makes long stages drag; difficulty comes from layout (shielded bricks, three-hit cores) rather than length. Asked that each new element first appears in an easy stage → the first stage of zones 3 and 4 uses few of them.
- **Test engineer:** the demo-clears-every-stage test must not depend on the demo's skill → lives topped up; the reachability checker must be shown to fail on a bad fixture → added; incremental = from-scratch for the pattern → the "pixel equals tile outside holes" test. Disagreed with a per-stage speed field ("one more thing to get wrong") → speed is a formula of the zone, not data.
- **Open disagreement:** designer would like stage names on screen; numbers only was chosen.
- **Demo soak after the shooter-aim fix** (2026-11-21, ~33 min) [measured]: 32 levels cleared (level 33 reached, levels cycling), no life lost, items caught split/wide/narrow/shoot = 55/48/47/43, 261 shots, 32 full refreshes (one per level clear, none during play), first ink median 137–183 ms, driver errors 0.

### Progress (2026-11-21)
- **Built and tested on the PC** (commits "Game: 10x7 brick grid" … "Device: stage tour build"): grid 10 × 7; brick types; eight pattern tiles (dots 4, crosses 5, masonry 10, diagonal 8, waves 10, diamonds 8, rain 8, chevrons 10 px of 256); 50 stages; zone speed curve; ALL CLEAR and laps; `game`, `demo` and `tour` firmware build (not flashed yet). `ctest`: 6/6, `test_game` ~50 s.
- **Clear times with the demo player** [measured on the PC, 4 seeds per stage, lives topped up; `STAGE_TIMES=1 build/tests/test_game_stages`]: mean 151 s per stage, worst 456 s (stage 37); per zone mean 128 / 173 / 144 / 171 / 136 s. All 50 stages ≈ 2.1 h of demo play. About 5–6 s per hit: the ball needs ~7 s for a paddle-to-bricks round trip at 50–60 px/s.
- **What the clear test found** (it exists to catch stages that cannot be finished; it found demo and design faults instead):
  - Demo, stage 8: one brick left in each top corner → the stalled demo aimed at their centre (the empty middle) and repeated one orbit for ever. Now it aims at one remaining brick, a different one after each paddle hit.
  - Demo, stage 46: ball landing by the side wall → the clamped paddle sent it the same wrong way every time. Now it plays off the wall (aims at the brick's mirror image).
  - Design: bricks above an unbreakable brick ("awning", "cup") took 4–8 min each even after two demo fixes, and a brick in a one-column slot between posts 240 s. Decision: such layouts are not allowed (rules above); twelve stages were redrawn. Unbreakable bricks are roofs, posts and side walls.
  - Stages 17 and 18 (two-hit bricks along both side walls) took 4–5 min → lightened.
- **Device check with the tour build** (2026-11-21, E1005; photos `IMG_4107`–`4115`). First run (IMG_4105/4106) froze after 38 and 49 s because the demo had almost cleared the stage — too short; the tour now puts the bricks back without a refresh and freezes at 120 s since the last full refresh. Each row below is one photo at 120 s (116 s of play, up to 3 balls, items at 1/2) [measured, one run each]:

  | Stage | Pattern (ink px) | Trails over the pattern | scans/s | full dark median |
  |---|---|---|---|---|
  | 5 | none | — (baseline) | ~11.7 | 513 ms |
  | 1 | dots (4) | none | ~11.4 | 656 ms |
  | 11 | crosses (5) | none (photo blurred) | ~10.5 | 856 ms |
  | 31 | diagonal (8) | none | ~10.3 | 816 ms |
  | 10 | diamonds (8) | none | ~10.8 | 659 ms |
  | 20 | rain (8) | none | ~13.9 | 674 ms |
  | 21 | masonry (10) | none | ~10.9 | 741 ms |
  | 30 | chevrons (10) | none | ~10.1 | 839 ms |
  | 41 | waves (10) | none | ~13.5 | 723 ms |

  - **No pattern left grey trails where balls crossed it**, up to the densest tiles. All eight patterns stay.
  - Scans/s are from the accept counter over the 120 s (stage 5's includes a little of stage 4). The rate is ~10–14 with and without a pattern: it drops from the single-ball ~18 because of three balls, items and shots, not because of the background. Full dark is 150–340 ms longer on the patterned stages than on stage 5, but each is one run with a different object load — not settled; a controlled A/B (same seed, pattern on/off) would be needed to call it a pattern cost.
  - Faint vertical grey bands under the brick columns where the demo's shots keep travelling (clearest on stage 31, also on 11, 30 and, weaker, on pattern-free stage 5) → from the shots, exaggerated by the tour's 1/2 item rate; whether a pattern makes them stronger is open. Faint smudges in the paddle row (pattern-free). Both go with the next full refresh.
  - Looks: unbreakable (hatched) bricks read at a glance. Open points: big motifs (diamonds, chevrons) are cut by the 2 px margins into fragments next to balls and bricks; the masonry tile reads as dotted horizontal lines, not brickwork; rain dashes resemble small shots. **Not verified on the device:** the three-hit brick's look — the refill puts back one-hit bricks, so none was in a photo.
- **Start menu on the device** (2026-11-21, D27; `-DINKPULSE_APP=game` flashed, photo `IMG_4116`): the PLAY / DEMO screen shows as drawn; DOWN started the demo with the demo tuning (log: "menu: demo", item drop 1/2). Not tried on the device: PLAY by touch or UP, the 30 s timeout. The device now runs this build (the tour was diagnostic).
- **Refactor before publishing** (2026-11-21, D28–D29): rendering split into `game_render.c`, one sound table (`sfx.c`) for device and PC, device drawing on `fb.h`, `test_game.c` split into six executables (`tests/test_game_*.c`, same 38 tests and check count), `stage_sheet` built by CMake, `bg_mockup` removed. Review fixes: tour refill no longer lands a brick on a ball, PC `--scans 0` no longer divides by zero, bring-up dot near the edge. README and MIT license added. Device builds (`game`, `demo`, `tour`, `soak`, `gaps`, `shapes`, bring-up) compile; not flashed.
- **Review fixes on the device** (2026-11-21, `-DINKPULSE_APP=game` at `8585f6f`, -O2): boots and plays normally, 0 errors. Analog power now goes off at rest in game mode (READY screen and pause: `off=2`); powering on again for the next scan took 82 ms (`on=2(82.3ms)`), so the first launch after a rest shows the ball up to 82 ms later. One-ball play: inked median 362–372 ms (p95 393 ms), rows per scan avg 34.5; demo with up to 3 balls: ~13.4 scans/s, rows avg 76, inked median 627 ms. Touch: the paddle follows the finger well (user). Not yet checked on the device: the 8-minute clean during a long stop (`clean_rule.h`).
- **Scans write only the driven bytes** (2026-11-21, `5163087`, `-DINKPULSE_APP=game`): each run is a rectangle of the bytes driving now or in the last scan, with its own RAM X window, instead of full-width rows. Demo on the device, same load as the full-width run before it (rows per scan avg 78.5 vs 75.9): bytes per scan avg 8,570 (full width ≈ 30,000), ~19 scans/s (was ~13–14), full dark median 340 ms / p95 440 ms (was 627 / 822), present-to-visible median 90 ms / p95 120 ms (was 171 / 232), errors 0, stack free unchanged (3756 B). No artefacts seen in 2–3 minutes of demo (user). Hand play with one ball, paddle swept edge to edge: bytes per scan avg 1,068, rows avg 28.9, full dark median 285 ms / p95 323 ms (full-width run: 362–372 / 393), present-to-visible median 74 ms / p95 87 ms (was 98 / 109); hardly any trace behind the paddle (user). Details: [how-it-works.md](how-it-works.md) §4.
- **Buzzer after a deep-sleep wake** (2026-11-21, `d68ff31`): powering off on USB power ends in deep sleep with the buzzer pin held low, and the wake did not release it, so there was no sound after power off and on. Fixed; on the device the menu beep and game sounds work both after a reset and after power off / on (user).
- **Exact pulse return for reversed pixels — rejected on the device** (2026-11-21, `7241ecc`, reverted): demo, 2 × 6: grey trails behind the ball and paddle, worse than before (user); rows per scan avg 48.8, bytes avg 3,823, full dark median 391 ms / p95 420 ms, errors 0. Reverted; D30.
- **STARFALL and the combined firmware** (2026-11-22): second game, start screen and attract mode; design, PC and
  device measurements in §13.
- **Device left on the reverted build** (2026-11-21, `56fb735`, `-DINKPULSE_APP=game`: driven-byte scans + buzzer fix, full budget for reversed pixels): demo clean again (user). Open: SPI 20 MHz (small gain now that scans send 1–9 KB), buffer placement (measure per-phase time first), the D30 middle ground (exact return toward black only), the 8-minute clean during a long stop (`clean_rule.h`) on the device, the `gpio_install_isr_service` error line at boot.

## 13. STARFALL — a second game: tap-only missile defence (2026-11-22)

Purpose: show the driver in a different way from BREAKER — many small movers at once (falling trails, shells, rings)
instead of one ball and a paddle — with a beep at once and ink within ~0.1 s of a tap, and no flashing during a wave.
Name and theme: D31. One firmware holds both games: D32.

### The game (own design; genre mechanics only)
- A moon colony: six domes and two flak towers on the ground, a sparse fixed star field (48 single pixels, a few plus
  signs; ~0.05 % ink) above. Meteors fall from the top as 1-px trails with a 3 × 3 head, each aimed at a dome or (one in
  four) a tower.
- **Tap a point:** a shell flies from the nearer tower with shells left (only its 2 × 2 head, 220 px/s — a dotted trail
  was measured too costly, below), a small X marks the aim point at once. On arrival it bursts into a ring (2 px outline) whose radius steps 4 → 8 → 12 → 16 every 120 ms, holds
  360 ms, then vanishes. A meteor head inside a ring is destroyed and bursts itself (radius up to 12): chain reactions.
  Points 25 × (chain depth + 1, at most 4).
- A meteor reaching a dome destroys it (rubble); one reaching a tower knocks it out with its shells for the rest of the
  wave. Game over when every dome is gone.
- **Waves** (`sf_wave()`): meteors 8 + 2(w−1) (≤ 30), speed 12 + 2(w−1) px/s (≤ 36), falling at once 4 + (w−1)/2 (≤ 10,
  and the run-time cap), mean gap 2.2 s − 0.15 s per wave (≥ 0.7 s). From wave 3 meteors may split into 2–3 on the way
  down (10 % per wave above 2, ≤ 40 %); from wave 5 a drifter crosses the sky at 18 px/s dropping a meteor every 2.5 s
  (two from wave 9; 150 points).
- **Between waves** (the natural stop, BONUS): trails are cleared, the panel gets its factory full refresh, and after
  2.6 s (the refresh plus the slow first update, D12) the count runs: 100 per standing dome, 5 per unused shell, with a
  jingle tick each; every third cleared wave rebuilds one dome. Then "WAVE n" (READY) waits for a tap (the demo starts by
  itself after 3 s). Each tower has 15 shells per wave.
- Controls: tap = fire (start / resume / restart when stopped); UP = start / resume; DOWN = pause. The tap's beep comes in
  the same loop as the touch-down, before the frame is presented.
- Sounds (`sf_sfx.c`, same note types and rules as BREAKER's table): blips for tap (4.4 kHz), empty tap (1.1 kHz),
  bursts (three 10–14 ms notes at pseudo-random pitches: fake noise), meteor down, split; jingles for drifter in/down,
  dome lost, tower lost, wave start, wave clear, bonus ticks, dome rebuilt, game over.

### Panel rules applied
- **Trails are drawn once and stay.** A growing line drives only its new head pixels. A destroyed trail is erased from
  its tail at `fade_steps_s` (default 60 steps/s ≈ 1 px per 20 ms frame) — never a whole line at once (black → white is
  the weak direction, D30). With 0 the trails stay until the wave ends; slots are then reused by dropping the oldest
  fading trail.
- **Rings step and hold.** Each radius is held 120 ms and the last one 360 ms, so the outline gets time to darken
  (full dark ≈ 0.39 s at 2 × 6); a smoothly growing ring would stay grey.
- **Caps** (run-time `sf_tuning_t`): falling ≤ 10, live rings ≤ 6 (a chain burst beyond is skipped; the meteor still
  dies; a shell's ring always appears, in a free slot or in place of an impact ring or the oldest chain ring), shells in flight ≤ 3. In the model, lowering them changed little (below): what costs is tall driven diagonals.
- **Cost model.** A scan writes up to 8 rectangles, each a band of rows as wide as the union of its rows' driven bytes.
  Two movers at the same height but far apart cost the whole strip between them. Device calibration: scan ≈ 40 ms
  activation + ~1.66 µs per RAM data byte; the BREAKER demo ran ~8,570 B/scan at ~19 scans/s.
- HUD (score, wave) sits in a white band above the spawn row, so trails never cross it. Static art (ground, domes,
  towers, stars) costs nothing while it does not change. Shells left show as white pips in the ground.

### Code
- Core `src/starfall/` (pure C11, 200 Hz tick, fixed point, own xorshift): `starfall.c` rules, `sf_render.c`,
  `sf_sfx.c`, `sf_demo.c` (computer player). Lines and rings come from `src/game/fb.c` (`fb_line`, `fb_line_part`,
  `fb_line_point`, `fb_circle`); a trail is drawn as steps tail..head of its fixed start → target line, so parts always
  equal the whole.
- Demo player: picks the uncovered meteor that lands soonest on a standing target, iterates aim point ↔ flight time
  (nearer tower, ring lead 150 ms), aims with ±5 px error and one shot in four 16 px off, waits 180–560 ms between
  shots; deliberately fallible (D34).
- PC: `starfall` (SDL, e-ink simulator on by default, `--demo`), `starfall_headless run|games` (per-wave load through the
  scan-budget model). Tests: `test_sf_core`, `test_sf_demo`, `test_game_fb`.

### Measurements on the PC (scan-budget model, 2026-11-22)
`inkpulse_scanload` / `starfall_headless` run frames every 20 ms through the driver's real `epd_scan.c` and game-mode
policy with a modelled scan time (40 ms + 1.66 µs per byte); "busy" = scans per second of panel time; p95 = the p95
scan's time [est.].
- Synthetic scenes (`load_scene.c`, 20 px/s lines, rings 4 → 16 px): 4 / 8 / 12 lines alone 24.1 / 21.3 / 18.9 scans/s;
  8 lines + 2 / 4 / 6 rings 13.7 / 9.5 / 7.9; 8 lines + 4 rings with trail erasing 8.5. Rings spread over many rows, so
  the 8-run limit merges them with line heads into wide bands.
- The game (demo player, waves 6–12, seeds 3–5): with dotted shell trails ~17 scans/s busy, p95 scan ~120 ms, 10.4 KB
  per scan; capping rings at 2–3, falling at 5, or leaving trails until the wave end changed this by < 1 scan/s. Shell
  head only: ~21 scans/s, p95 ~65 ms, 3.9 KB — a fast shell keeps ~80–100 rows of its diagonal driven (head path and
  fading trail), and that band widens to cover everything at those heights. **Decided: no shell trail.**
- After the denser waves (above), waves 6–14 over seeds 3–6: 19.4–20.6 scans/s busy, p95 scan 72–78 ms, 4.8–6.8 KB per
  scan, peak 4–5 falling and 8–9 objects alive (the demo destroys meteors fast). The BREAKER demo ran ~19 scans/s on the
  device. Wave length 25–60 s (drifter waves are the long ones).
- Trails fading at 60 steps/s vs left until the wave end: within ±0.4 scans/s; fading stays (the screen stays readable).
- Demo player, first version (24 seeds): cleared 8–11 waves (mean 9.9) and hardly let a meteor through. After the device
  check (user: "too good") it lets each meteor come down to a height of its own, misses one shot in four by 16 px and
  leaves one meteor in 14 alone: waves cleared 4–8 (mean 6.7), 30 domes lost in waves 1–3 over 24 games, never game over
  before wave 4, a game ~5–6 min. Model, waves 4+: up to 9–11 falling, 13–15 objects alive, 17–19 scans/s while busy.

### Expert persona review
Imagined reviewers: an e-paper engineer, an arcade game designer, an embedded C reviewer.
- **E-paper engineer:** the danger is erase volume, not draw volume — trails that vanish at once would be long black →
  white strokes. Agreed with tail fading; asked that the fade rate be measured against "leave until wave end" on the
  device, since leaving them costs nothing during the wave but piles residue for the clean → the load test runs both.
  Asked for stepped rings instead of a filled disc (a disc erases its whole area) → adopted. Disagreed with the 3 × 3
  meteor head ("a moving blob never darkens") → kept: it is what reads as the meteor while the trail fills behind it;
  check in the photo.
- **Arcade designer:** chains are the fun — keep the ring big enough (16 px) and the chain ring nearly as big (12). Wanted
  ammo pressure and the towers as targets so the player has to defend them → towers can be knocked out for a wave.
  Wanted waves short (30–90 s) so the bonus pause comes often — it is also the panel's clean → the wave formula keeps
  early waves near 40 s. Disagreed with the rebuilt dome ("softens the end") → kept every third wave so demo games run
  longer.
- **Embedded C reviewer:** all state static and bounded (24 meteor, 4 shell, 8 ring slots, 32 events per tick); integer
  maths only; one deterministic RNG; the hash covers the state for replay tests. Asked that splitting can never exceed
  the slots (children are dropped when no slot is free, counted in the split event) and that a full event list drops
  events rather than writes past it → both in the code and tested by long random play.
- **Agreed outcome:** caps as run-time tuning, sized by measurement; trails fade from the tail by default.

### Device check (2026-11-22, `-DINKPULSE_APP=game`, E1005, logs + photo `IMG_4140`)
- Start screen looks right (user); a DEMO pick no longer bounces back (fixed after an independent review: held input
  at the start of a run), pause + DOWN goes back to the start screen, attract mode ran the STARFALL demo for 190 s and
  then switched to the BREAKER demo at its next stop, as designed (D32). No flashing during a wave, only the full refresh
  after a wave is cleared (user). "Lively" (user). Errors 0 in every driver line.
- Load by wave, from the driver's `epd:` lines (cumulative counters, one window per ~45 s; scans/s include the stop's
  refresh) [measured, demo with up to 9–10 falling]:

  | Wave | scans/s | bytes/scan | tap → visible median / p95 | falling at once (peak) |
  |---|---|---|---|---|
  | 1–3 | 18–20 | 1.3–3 KB | 75–82 / 89–119 ms | 4 |
  | 4 | 18.0 | 3.0 KB | 76 / 93 ms | 5 |
  | 6 | 15.3 | 10.9 KB | 88 / 108 ms | 8 |
  | 7 | 15.1 | 11.7 KB | 83 / 141 ms | 8 |
  | 8 | 15.5 | 10.5 KB | 72 / 85 ms | 9 |
  | 9 | 13.0 | 14.6 KB | 133 / 163 ms | 9 |

  Full dark ("inked") median 284–332 ms through wave 8, 495 ms in wave 9. The model's bytes were 20–35 % low for the
  late waves. Through wave 8 a tap shows within ~0.1 s (median); the busiest wave before a game over is slower. Capping
  falling meteors at 7–8 changed the model by < 1 scan/s (split children and drifter drops pass the cap), so the caps
  stay; a cheaper late game would need fewer splits or rings — open.
- Grey after a long wave (photo at wave 6+, just before the clean): barely any (user).
- Bug found in the log: after a game over the demo did not fire (its next-shot tick belonged to the old game) →
  regression test `test_demo_fires_after_restart`, fixed, re-flashed.
- The device now runs this build (`-DINKPULSE_APP=game`).


### Review from the player's view (2026-11-22)
An independent read-only review followed a player from the start screen to game over. It found no wasted CPU or memory
worth changing (PC: ~22 µs per 20 ms frame, game state ~1 KB; no single element dominates scan cost). Fixed, PC only,
regression test first:
- The bonus counted the dome rebuilt every third wave as well: the extra tick cut off the rebuilt jingle and added +100.
- A pause did not stop the game clock, so after a pause (or the demo's 3 s break) a meteor and the drifter arrived on
  the first tick of play.

Fixed on the device (flashed `-DINKPULSE_APP=game`, checked by the user and the log):
- A restart from GAME OVER is now a stop (optional `restarted()` op, STARFALL only): the demo's next WAVE 1 screen gets
  its own full refresh (log: FULL at GAME OVER, then 4 s later at WAVE 1).
- A frame sent with a full refresh is drawn without the hint; the hint appears only after the flashing (user).
- Pause, then DOWN leaves only once the hint shows; a quick second DOWN resumes (both games; user).
- UP on the start screen restarts the 30 s timeout (log: attract 30 s after the last UP).
- Later start screens (game mode): highlight moves left no ghost (user) — no change.

Fixed in code, device check pending (PC tests pass, `-DINKPULSE_APP=game` builds without warnings):
- BREAKER's new game from GAME OVER and next lap from ALL CLEAR land in the new game's break, quiet like the screen
  before, so they had no full refresh; they are now a stop (`game_restart_step`, wired as `restarted()`). Nothing moves
  during the new game's 2.2 s break; the demo launches 3.4 s after the FULL (a player's tap, as at every serve, from 2.2 s).
- The first start screen after boot ran in normal mode, so the driver washed the highlight's rows (log: `wash 3/idle 3`);
  it now runs in game mode like the later ones (D35).
- STARFALL's automatic break (8 min without a FULL) now beeps (the pause event was cleared before it was played).

Fixed, PC only: `sf_hash` hashes fields, not padding; shell speed is at least 1 (`--shell-speed 0` divided by zero).

Still open:
- Builds that go straight into a game (`demo`, `tour`, `starfall`) and the load test turn game mode on before the
  driver's first picture; the mode change wakes the refresh task, which may then make its boot FULL of a blank image and
  draw the first picture by scans. Not checked on the device.

Demo speed and sound (2026-11-23, D37, D38):
- Speed spike on the device: build-time `-D` settings for the ball speeds; builds with caps 90, 105 and 120 (the demo's
  creep +5 every 2 hits). 105 looked good, 120 too fast and shaky (user). Made the demo's default; PLAY unchanged.
- Start screen: a SOUND ON/OFF box (bottom left; the hints moved right). Layout checked in a PC render of the
  screen's drawing; PC tests pass and `-DINKPULSE_APP=game` builds. Device check pending.

Rename (2026-11-23, D41): the brick-breaker BREAKER is now INKPULSE — start screen, PC binaries (`inkpulse`,
`inkpulse_headless`, `inkpulse_scanload`), CMake targets, symbols and current docs. Entries above keep the old name.

Release packaging (2026-11-23, D40): version 1.0.0 in `targets/sticky/version.txt` (ESP-IDF's app version);
`tools/package_release.sh` builds `-DINKPULSE_APP=game` from scratch, checks the built version, and writes
`dist/inkpulse-1.0.0-merged.bin` (367 728 bytes, one image at `0x0`) with its SHA-256. Not flashed; untagged.

Registry CI check (2026-11-23, D42): the registry builds with a plain `idf.py -D PROJECT_VER=… build` on
`espressif/idf:v6.1`; the device build now defaults to `game` (`bringup` is explicit, unknown values fail). A copy of
`LICENSE`, `README.md`, `src/` and `targets/sticky/` built alone with that command as 1.0.0 (start screen compiled in).

Registry entry draft (2026-11-23, D42): `tools/registry/` holds `firmware.json`, the entry README and `export.sh`, which
writes the entry into a registry clone (source from the `v<version>` tag, else HEAD). Checked against registry
`4dc5d20` with a stand-in preview: `npm test` 87/87, `npm run validate` passes, the build matrix lists
`firmwares/inkpulse/source/targets/sticky` (v6.1, esp32s3, 1.0.0), and the registry's own `package-esp-idf.mjs` packaged
a local build of that copy into a 3-part manifest. URLs point at `github.com/oranke101/inkpulse` (organization created 2026-11-23, nothing pushed yet). Open: the real
preview photo (`tools/registry/preview.jpg`), the device test record.

Device check of the release image (2026-11-24): `dist/inkpulse-1.0.0-merged.bin` (367 728 bytes, SHA-256
`243ac589…37e8`, built from `871388c` by `tools/package_release.sh`, untagged) written at 0x0 at 460800, hash verified.
Boot log: SSD1677 and GT911 found, game mode at 2 × 6. Start screen shows INKPULSE / STARFALL (first look at the
renamed box on the device); play and demo work (user). The registry test record still needs the CI-built package.

## 14. Tilt input — the accelerometer, first on the INKPULSE paddle (2026-11-25)

Purpose: the board's accelerometer as a game input. Step 1 (this section): tilt moves the INKPULSE paddle, which also
proves the driver. Step 2: a tilt maze as the third game (its own section, after step 1 is checked on the device). D43.

### Sensor
- I2C0 (SDA GPIO1, SCL GPIO0) at 0x6A, expected to be an ST LSM6DS3TR-C (WHO_AM_I 0x0F = 0x6A); accelerometer on at
  104 Hz, ±2 g (CTRL3_C = 0x44: block data update, address auto-increment; CTRL1_XL = 0x40), gyro left off. One 6-byte
  read from OUTX_L_XL (0x28), 0.061 mg per LSB. Gravity in screen axes (x right, y down, z out of the screen) from the
  chip's (which read the opposite of gravity): x = −raw Y, y = −raw X, z = −raw Z [measured 2026-11-25: ID 0x6A at
  boot; upright y ≈ +900, on the stand z ≈ −550 (leaning back ~33°), right edge down → x > 0].
- Off before power-off / deep sleep (CTRL1_XL = 0). A missing chip or wrong ID = no tilt (`HAL_ERR_NOTSUP`, the games
  play as before); a failed read leaves the last state and skips the loop (`HAL_ERR_IO`).
- Read only by games that ask for it (`app_game_t.uses_accel`), once per 20 ms loop, 400 kHz, short timeout.

### Mapping (`src/game/tilt.c`, plain C, PC tests)
- Gate: a sample whose size is far from 1 g (|g| outside 0.75–1.25 g: a tap, a button press, a knock) is dropped, and
  so are the next 150 ms of samples. Low-pass, time constant 80 ms.
- Neutral = the pose when play begins: the app re-zeroes on every loop outside play (READY, pause, breaks), so the
  angle the player holds at the launch tap is level.
- Rate per axis: dead zone 60 mg (≈ 3.4°) → 0; full rate at 350 mg (≈ 20°); permille, signed.
- INKPULSE: `game_input_t.tilt` (permille) moves the paddle at up to `GAME_PADDLE_TILT_SPEED` (240 px/s, the key
  speed); a touch target wins; the demo ignores tilt. Velocity, not position: a unit on its stand played by touch never
  sees the paddle move by itself, and no menu option is needed.

### Panel rule
- A still unit must drive no paddle pixels (the paddle band is the most-driven rows). Guarded by a PC test with noisy
  still samples; on the device the `epd:` rows per scan are compared with touch play (avg 34.5, §10).

### Expert persona review
- **Embedded engineer:** wants the read off the frame path if it ever blocks → 400 kHz, one 6-byte transaction,
  short timeout, NOTSUP after a failed probe so the loop never asks again; only games that use it read it.
- **Game designer (motion controls):** velocity control is right for a paddle the player also drags; position control
  feels faster but snaps when the finger lifts. Display lag (~0.1–0.3 s) can make velocity overshoot → speed is one
  macro, judged on the device; the mapping stays in one pure function so a swap is cheap.
- **E-paper engineer:** the dead zone and the jolt gate matter more than the filter: a paddle that creeps one pixel
  every second keeps the paddle band scanning → PC test for "still = zero moves".
- **Disagreement:** the game designer would re-zero only at a launch tap; the embedded engineer prefers re-zeroing all
  through a stop (no edge to miss). Adopted the latter — same effect, no state.

### Progress
- PC (2026-11-25): `src/game/tilt.c` and `game_input_t.tilt`; `test_game_tilt` (still unit with ±25 mg noise for
  10 min → zero, jolts, rate shape, paddle speed and walls, touch wins) and all other tests pass.
- Device code: driver `bsp/accel_lsm6.c`, read in `app_loop.c` for games with `uses_accel`; INKPULSE logs
  `accel=x/y/z mg reads= tilt= moves= dropped=` in its 10 s line. `-DINKPULSE_APP=game` builds without warnings.
- Device (2026-11-25, `-DINKPULSE_APP=game` at `4494f60`; the device ran another firmware before, full backup taken
  first): boot line `LSM6DS3TR-C id 0x6A`. Played by tilt in the hand — "works well, I like it" (user). Log over the
  first 40 s [measured]: 50 reads/s, tilt drove the paddle in 1101 of ~2000 loops, 44 samples dropped by the jolt gate
  (taps); rate followed the hold angle both ways (±0.5 at x ≈ ±200 mg). Driver: 741 scans, rows avg 32.9 (max 85),
  1.4 KB per scan, shown median/p95 76/88 ms, inked 292/318 ms, 0 errors — as touch play (rows avg 34.5, §10). At the
  stop the rate went back to 0. The z sign was the opposite of gravity (unused by tilt, which looks at |g| only); fixed
  to −raw Z with the others.

## 15. INKWELL — a third game: tilt maze (2026-11-25)

Purpose: show that tilting the unit gives game-speed feedback on e-paper — a ball that rolls the way you lean it, with a
click from the buzzer when it hits a wall, and nothing on the panel but one moving ball. Builds on §14 (D43). Name: INKWELL
(D44). Genre mechanics only (tilt a board, roll a ball past holes to a goal); own
layouts, art and sounds — no names or layouts from any existing tilt-maze toy or game.

### The game
- One stage = one screen: a maze of wall tiles, holes and a goal on a 20 × 11 grid of 20 px tiles (400 × 220) under a
  20 px HUD (stage, time, balls left).
- Ball 12 px (the INKPULSE ball's size: known to stay dark at its speeds, D15/D37). Tilt (both axes of `tilt.c`) gives
  acceleration up to 300 px/s² at full tilt, rolling friction, speed cap 90 px/s (between D15's 75 and the demo's 105,
  which looked good on the device). Walls bounce with restitution ~0.4.
- A hole swallows the ball when its centre is over the hole: a ball lost, back to the stage's start. The goal clears
  the stage. 5 balls per game; score from the time left on each stage; after the last stage, lap 2 a little faster
  (as INKPULSE).
- Start of each stage: the maze comes up with the stop's full refresh, "HOLD LEVEL — TAP TO START"; level is taken at
  that tap (as §14). DOWN = pause, a tap resumes.
- Sound (buzzer, one table for device and PC like `sfx.c`): wall click — pitch and length from the impact speed, none
  below a threshold (no buzz while sliding along a wall); falling sweep for a hole; rising arpeggio at the goal; a short
  tick every second in the last 10 s of the stage timer.

### Panel rules applied
- Walls, holes and goal are static: drawn once with the stage's full refresh, zero scan cost after. Wall tiles drawn
  solid or hatched (to decide on the device; static ink costs nothing either way).
- One mover: the scan load of the INKPULSE ball alone (rows avg ~30, ~18 scans/s, §10). Erasing behind the ball is the
  same black → white as INKPULSE's ball; the 8-min gap test found no marks.
- Every stage ends in a natural stop (goal, hole, time up, pause) → factory FULL then (clean_rule.h). A stage that runs past
  8 min gets the usual requested break.

### Code (same pattern as STARFALL)
- Core `src/inkwell/` (plain C11, 200 Hz tick, fixed point): rules and physics, stage table (rows of characters:
  `#` wall, `O` hole, `S` start, `G` goal), render, sfx, demo player. Input: tilt x/y in permille, plus tap/pause edges.
- Device `targets/sticky/main/inkwell_app.c` (ops for `app_loop.c`, `uses_accel`); the start screen grows to three games
  (3 × PLAY/DEMO) and attract mode rotates three demos.
- PC: SDL frontend (mouse offset from the window centre or arrow keys = tilt, e-ink simulator), headless runs through
  the scan-budget model. Tests: physics (no tunnelling through a wall at the cap, corners, a resting ball stays still
  on a level board — zero drawn pixels), holes and goal, stage table checks (every stage solvable: a path from S to G
  for the ball's size), determinism.
- Demo player: path on the tile grid (BFS, keeping clear of holes), steers by tilt toward the next waypoint (PD), with
  noise so it sometimes falls in a hole (as D34).

### Steps
1. Core, 10 stages, render, sfx, tests; PC frontend and scan-budget numbers.
2. Device app and three-game start screen; flash, check (logs + one photo of a stage for wall looks).
3. Demo player and attract mode.
4. More stages (towards 30), from what step 2 shows.

### Expert persona review
- **Game designer (tilt games):** tilt controls feel good only when the ball has weight — acceleration plus friction,
  not velocity = tilt; agrees with the cap. Wants short stages (20–60 s) with one new idea each (a narrow bridge
  between holes, a corridor of holes, a long loop) → stage table ordered by idea; the first stage has no holes.
- **E-paper engineer:** one ball is the easiest load this project has; the risk is a ball resting against a wall and
  jittering by a pixel from sensor noise → the physics test "resting ball draws nothing" and the §14 dead zone; a
  resting ball must snap to rest (speed below a threshold → zero).
- **Embedded engineer:** reading the sensor every 20 ms costs ~0.3 ms of the loop at 400 kHz; fine.
- **Sound designer:** a passive buzzer clicks well at 2–5 kHz for 5–15 ms; impact speed → pitch is readable; don't play
  rolling noise (one tone at a time would mask the clicks).
- **Disagreement:** the game designer wants analog holes (the ball tips in at the edge, with a short roll-in
  animation); the e-paper engineer wants no animation over the hole (a growing or shrinking ball draws grey). Adopted:
  the ball disappears at once over the hole, the sweep sound carries the moment.

### Progress
- Step 1 (PC, 2026-11-25): core `src/inkwell/` (physics, 10 stages, render, sfx), `test_iw_core` (every stage has a
  path; a level board leaves the playfield unchanged for 20 s; a ball tilted into a wall stays on one pixel for 3 s
  without clicks; walls hold under random tilt on every stage; cap, holes, goal, laps, timer, pause, determinism).
  PC game `inkwell`, `inkwell_headless`. Scan-budget model with a wandering player [est.]: ~24 scans/s while the ball
  rolls, rows avg ~26 (max ~77), ~750 bytes per scan, present → ink ~70 ms avg — lighter than INKPULSE's one-ball play.
- Step 3 (done with step 2, so one flash covers both): demo player `iw_demo.c`. The plain path follower never fell in
  (190 stages an hour); random wobble did not change that (its steering corrects it). It now slips towards a hole
  next to its path one time in 40 on entering such a tile: 12 seeds ~18 stages per game (3–35), ~5–6 min, every game
  ended by holes. `test_iw_demo`.
- Step 2 (device code): `inkwell_app.c`; start screen with three rows (INKPULSE, STARFALL, INKWELL × PLAY/DEMO; rows
  56 px apart, boxes 48 px tall); attract mode rotates the three demos (3 min each). `-DINKPULSE_APP=game` builds
  without warnings. Not flashed yet. Device check: the start screen's three rows, INKWELL by tilt (feel of the
  acceleration, speed cap, holes' pull), wall clicks, the ball vs hole looks, `epd:` load; the demo in attract mode.
- Fixes before the first flash (independent review): (1) pitch — held upright, y is near 1 g, so the raw y offset gave
  rates 126 / −330 for ±15°; axis 1 of `tilt.c` is now the angle about the screen's x axis from y and z (±686 from any
  pose; `test_pitch_symmetric`). (2) The next stage is loaded at the goal, so the stop's full refresh draws the new maze
  ("CLEAR / NEXT: STAGE n"); before, it came 2.2 s later by scans. Device check also: the y sign (only x was seen on the
  device), walls under the STAGE and hint boxes re-inked by scans at the start (stages 8–10) vs walls drawn by the FULL.
- **Device check passed** (2026-11-26, `-DINKPULSE_APP=game` at `c4874d8` plus comment-only commits; bootloader,
  partition table and app written over the other firmware without a new backup, at the user's word): boot finds the
  accelerometer (`LSM6DS3TR-C id 0x6A`), panel errors 0. The user played in the morning on battery — start screen with
  three games, INKWELL by tilt, sounds, demos: "I like all of it" — and accepted it as the device check (user). The USB
  link dropped after boot, so there are no play logs: the y sign, the `epd:` load in INKWELL and the walls re-inked
  under the boxes were judged by eye only, not measured. This build also carries the z-sign fix of §14.
- Step 4 (PC, 2026-11-26): stages 11–30 (`iw_stages.c`; stages 1–10 unchanged), one idea each, in three groups.
  11–17: tight switchbacks, hole slalom, a trap door near the goal, a long loop with corner holes, islands of holes, a
  narrow ring studded with holes, shortcut bridge or long way. 18–24: a spiral, diagonal fences of holes, holes behind
  doors, a bridge with a corner, a diagonal bridge, a moat round the goal, a review maze. 25–30: a river through a sea
  of holes, a one-tile maze whose turns overshoot into holes, islands joined by bridges, rings of holes, one-tile lanes
  between rows of holes, the finale. Time limits 60–150 s, each ≥ 2.5 × the demo's worst clear time (20 seeds per
  stage; demo clears 6–35 s). The demo clears every stage alone; without its slips it never falls on any. A first sea
  of holes (one-tile path, 43 tiles beside holes) cost the demo 7.6 balls per clear and stopped every game at 24; it
  became a two-tile river with necks (0.8), and group 3 was ordered by the demo's falls per clear (0.65–3.3).
  Demo over 12 seeds [PC]: 17.2 stages per game on average (3–27), 2.0–8.5 min, mean 5.8 min, every game ended by
  holes. `test_iw_demo`: the best game must now reach the third group (≥ 24 stages) instead of a full lap — the slips
  add up to ~8 expected falls before stage 25 against 5 balls, so no game laps 30 stages without retuning the demo
  (and stages 1–10's numbers with it). The 3-min attract demo shows only the first stages; whole demo games reach
  the last group rarely.

Release image with three games (2026-11-26, D45): `tools/package_release.sh` at `bee398d` (30 INKWELL stages) wrote
`dist/inkpulse-1.0.0-merged.bin` (382 640 bytes, SHA-256 `d4742a14…f210c`); it replaces the two-game image of
2026-11-23/24. The script's "uncommitted changes" warning came from the untracked `docs/test.md` only (tracked files
clean). Untagged until the device check of this image; stages 11–30 not yet played on the device.

Refactor (2026-11-26, after the release image above): shared helpers for the three cores (`src/game/util.h`,
`game_sfx_set`), byte-wide `fb_fill_rect`, word-wide `epd_scan_accept`, one present and hint helper in `app_loop.c`;
fixes: the INKWELL demo after a game over, INKWELL break requests outside play, a failed present losing its changes,
touch init error paths. Then: a STARFALL shell's ring always appears (the cap skips chain bursts only), one SDL module
for the PC games (smoke tests in ctest), a buzzer mutex against the stop-timer race, INKPULSE log counts per run, an
atomic scan-shape request. PC tests pass and the device builds are clean, but this code is **not yet on the device**:
the release image at `bee398d` predates it, and it would need a rebuild and a device check before it replaces that image.

Registry re-check (2026-12-01): the registry's rules have not changed since 2026-11-17 (contributing guide, schema,
validator; CI build and ESP-IDF packager since 2026-09-04); later commits there only add or update other entries.
Against registry `56af32b`, the entry exported from `ff99b9a` (three games) passes the validator, the build matrix
lists it (v6.1, esp32s3, 1.0.0), a plain `idf.py -D PROJECT_VER=1.0.0 build` of the copy is clean (0 warnings), and
the registry's packager makes the 3-part manifest (app 318 384 bytes). Tag `tilt` added. PC tests 26/26.
Before the release: rebuild the image from HEAD (the `bee398d` image predates the refactor and the buzzer fix
`ff99b9a`), check it on the device (sound, INKWELL stages 11–30), tag `v1.0.0`; the preview photo must show the
three-game build.

Launch preparation without the device (2026-12-01): README section "Install on a Sticky" (Playground, release image
with esptool, going back); registry pull request body `tools/registry/PR.md` (device-test fields left TODO); release
notes `docs/releases/v1.0.0.md` (SHA-256 TODO until the tagged image); `.github/ISSUE_TEMPLATE/` bug form (version,
game, stage, install path, photo/log). History re-scanned: no private identifiers in 137 commits. Waiting on: the
Sticky turn from the shared-device hub (not requested yet), photos and video, then the private push.

Repository (2026-12-01): `origin` = github.com/oranke101/inkpulse, private, `main` pushed; push only when the user
asks. No CI/CD (GitHub Actions) until the public launch — a waste of resources before then (user).

More launch preparation (2026-12-01): INKWELL stage tour `-DINKPULSE_APP=iwtour` (from stage 11: stage held 8 s for a
photo with one beep, then the demo plays it ≤ 30 s; DOWN = next) so stages 11–30 can be checked on the device in
~15 min; the device-check steps and the launch posts are drafted outside the repo; `THIRD_PARTY_NOTICES.md` lists
the components in the firmware image (from `inkpulse.map`: ESP-IDF, FreeRTOS, Mbed TLS, TLSF, Newlib, Xtensa HAL,
GCC runtime). The release image must be rebuilt (the tour touched `inkwell_app.c`).

Attract-mode limit (2026-12-02, D46): after 30 min of demos without input the start screen stays still until a choice
(`menu_grid` timeout 0 = none); the next game re-arms the attract mode. `-DINKPULSE_APP=game` builds clean; not yet on
the device — part of the 1.0.0 device check (leave the unit alone 30 min, the log line "attract: 30 min without input").

## 16. Before 1.0.0 — RTC cleared at boot, notice on the SSD2677 (2026-12-05)

Decisions D47 and D48. Small board-level fixes before the release image; no game changes.

### RTC (D47)
- **Facts** (measured on the E1005; Seeed's public schematic [OSHW-reTerminal-Sticky](https://github.com/Seeed-Projects/OSHW-reTerminal-Sticky)
  Rev V01): the PCF8563 at I2C0 0x51 runs from an always-on LDO; its INT (open drain, active low) pulls the 3.3 V
  regulator's enable node, like the power button and the latch. An armed timer turned the unit on from off after ~2 min
  (boot: Control_2 TF + TIE, reset reason power-on); with TF left set, cutting the latch did not turn it off (deep sleep
  at ~24 mA on battery instead). Other firmware on the unit can leave an alarm or timer armed.
- **Design:** at every boot, right after the latch, for every app: read Control_2 (for the log only), then write
  constants — alarms 0x09–0x0C = 0x80 (AE = 1, disabled; the reset value) in one burst, Timer_control 0x0E = 0x03
  (TE = 0, TD = 1/60 Hz, the datasheet's power-saving value), and last Control_2 0x01 = 0x00 (AF, TF cleared, AIE,
  TIE off; bits 7–5 written 0 as the datasheet requires — NXP PCF8563 data sheet Rev. 11.1). Sources first, flags last, so a running timer cannot set TF
  again. 0x0D (CLKOUT) and the time registers are not written. No read-modify-write: the undefined bits read back
  garbage. Every write is tried even if one fails; errors are logged and the boot goes on; a failed clear is
  retried once after display and touch init (the I2C0 chips share the peripheral rail switched on at boot).
- **Code:** pure `bsp/pcf8563_clear.c` (the write list and the log decode, PC test `test_pcf8563`), `bsp/i2c0.c`
  (one shared I2C0 bus, used by the RTC clear and the accelerometer), `bsp/rtc_pcf8563.c` (the I2C writes).

### SSD2677 notice (D48)
- **Facts:** units made from about November 2026 have an SSD2677 (Seeed PCN20261111-001); its public command set has
  no waveform write, so the per-pixel scans cannot run. The driver detects it by BUSY's idle level after reset.
- **Design:** the game builds (`APP_GAME`: the release and the game tours) check the detected chip after display init;
  on an SSD2677 they show one still notice with the factory full refresh and only poll the power button (hold 2 s =
  off). The developer apps (bring-up, soak, load) still run, for later SSD2677 work. "Unknown" (BUSY fluctuating)
  stays as today: assume SSD1677 and run the games — a steady HIGH is the SSD2677's signature, and blocking a working
  panel on a noisy sample is worse than trying. The notice text is a pure table (`notice.c`) tested on the PC for width
  and glyphs; the font gets a `/` for the restore link. `-DINKPULSE_NOTICE=1` forces the notice so it can be looked
  at on an SSD1677 unit.

### Expert persona review
- **Embedded engineer:** wants the clear independent of the accelerometer probe (a missing IMU must not skip it) and
  constants instead of read-modify-write → adopted. Asks for a short I2C timeout so a stuck bus costs milliseconds.
- **Power engineer:** clearing at boot covers the reported case (unit will not turn off). Clearing again before power
  off would also cover an alarm set while running, but nothing in this firmware sets one → boot only.
- **Product / support:** the notice must say what the user can do, not only what is wrong: the restore link to Seeed's
  official firmware. Prefers the chip names on screen, since buyers cannot tell the units apart otherwise.
- **E-paper engineer:** one factory full refresh, then nothing — the safest use of an untested controller path.
- **Disagreement:** product wants "unknown" to show the notice too (a misread could start scans on an SSD2677); the
  embedded engineer points out an SSD2677's BUSY idles steadily high, so a fluctuating sample points to noise on an
  SSD1677.
  Adopted: unknown runs the games.

### Progress
- Code (2026-12-05, branch `feature/rtc-ssd2677`): RTC clear at boot (`pcf8563_clear.c` pure + `test_pcf8563`,
  `rtc_pcf8563.c`, shared `i2c0.c`); notice on an SSD2677 (`notice.c`, layout and glyph test in `test_game_fb`, `/`
  added to the font, `ssd1677_chip_runs_scans` tested in `test_epd_scan`); docs and restore link. PC build and 27 tests
  pass; `game`, `iwtour` and `game` with `INKPULSE_NOTICE=1` build clean. **Not checked on the device:** the RTC log
  line and that the writes take (and an armed timer then no longer keeps the unit on), the forced notice on the
  SSD1677, and the notice on a real SSD2677 — the SSD2677 full-refresh path has never run on one.
- Merged into `main` (2026-12-05, `31eccda`). The 1.0.0 release image was rebuilt from it with
  `tools/package_release.sh` (`dist/inkpulse-1.0.0-merged.bin`, SHA-256 `7e5c588c…e206e8`; not tagged yet). Still to do
  before the tag: the 1.0.0 device check with this image (now also the `rtc:` boot line, on a cold battery power-on too,
  and power off after a timer was left armed), one look at the notice with `-DINKPULSE_NOTICE=1`, then tag `v1.0.0` on
  the commit the image comes from and put its SHA-256 into `docs/releases/v1.0.0.md`.
- Going public (2026-12-14, D49): the device check is dropped (the unit's display is broken) and the Playground listing is
  set aside; the release notes list what has not run on a device. 1.0.0 is tagged on the commit the published image
  is built from.
