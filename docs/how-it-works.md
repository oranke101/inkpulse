# How it works: smooth motion on an e-paper panel

E-paper is known for slow, flashing updates. Inkpulse runs three games on one at about 18–20 updates per second,
with no flashing during play: INKPULSE, a brick-breaker; STARFALL, a missile defence with many small objects moving at
once; and INKWELL, a tilt maze played with the board's accelerometer. This page explains how, mostly with the brick-breaker as the example, using only numbers measured on the device
(one Seeed reTerminal Sticky E1005 with an SSD1677 controller), produced by the PC simulator in this repo, or simple
arithmetic from those. The measurement log is in [plan.md](plan.md) §10; the reasons behind each choice are in
[decisions.md](decisions.md). All of the code, the display driver included, is in this repository under the MIT
license.

The core idea — drive each changed pixel with a few short pulses instead of refreshing a window — was shown earlier by
[PaperBoy](https://gitlab.com/zephray/paperboy) (raw panel, M5PaperS3) and [InkBoy](https://github.com/kuslota/InkBoy)
(SSD1681 controller), both running Game Boy emulators on e-paper. What follows is how it works on the SSD1677 and the
800×480 panel of the Sticky, and what a game adds on top.

![The game through the e-ink simulator: target frame above, simulated panel below](media/sim.gif)

*Top: the 1-bit frame the game draws. Bottom: what the PC simulator predicts the panel shows. The simulator errs on
the pessimistic side: its linear ink model leaves the moving ball grey, and every erase leaves a faint residue that
stays until the panel is cleaned, and nothing cleans it in this clip, so trails (and the ghost of the "LEVEL 1" box)
build up. On the device with the game's settings these trails were not visible (see [section
5](#5-ghosting-and-cleaning-at-natural-stops)). Made with [`tools/make_sim_gif.py`](../tools/make_sim_gif.py).*

## 1. Why e-paper is slow

An e-paper pixel is a layer of charged black and white pigment. Moving the pigment takes a sequence of voltage frames,
called a waveform, and the panel holds the image without power once it stops. The controller (here an SSD1677
driving 800×480 pixels) runs one waveform at a time over a rectangular window: it reads the old and new image from
its RAM, drives every pixel in the window through its frames, and reports busy until the last frame is done.

While a waveform runs, nothing else can start. A change that arrives meanwhile waits for the current refresh to
finish and then for a refresh of its own. The refreshes available without per-pixel scans take, as measured:

| Update | Time | What it is for |
|---|---|---|
| Factory full refresh | ~1.7 s | Flashes the whole screen black and white; cleans up everything |
| Factory partial refresh | ~0.5 s (up to 0.64 s with reset and plane rewrite) | Changes a region without flashing |
| Short DU waveform (5 frames at 50 Hz) | 183 ms | The fastest black/white change |

Even the fastest of these gives about 5 updates per second, and only if every update waits its turn. For a ball moving
at 50 pixels per second that means jumps of about 9 pixels, with each new position drawn only after the previous
one finished.

## 2. Per-pixel scans

The driver in [`targets/sticky/main/bsp/`](../targets/sticky/main/bsp/) splits the work differently. Instead of one long
waveform per update, it runs a stream of very short refreshes, called *scans*, and decides pixel by pixel which ones
take part in each scan. (In the code this is refresh mode "B".)

- Every changed pixel gets a **counter**: the number of pulses it still needs to reach its new colour.
- Each **scan** is two waveform frames (about 40 ms of panel activity). It drives only the pixels whose counter is
  above zero, one short pulse each, and decrements their counters. Every other pixel is left alone.
- A new picture does not wait. When the game presents a new frame, the driver compares it with what the panel is
  heading for, re-arms the counters of the pixels that changed, and those pixels **join the next scan**. Pixels that
  did not change keep counting where they were.

The controller decides per pixel whether to drive it from two bits it holds for every pixel (in two RAM planes). The
driver writes those bits so that a pixel with pulses left is driven towards black or white, and a pixel with nothing
left gets "no change". The scan state is plain C and is tested on the PC against a fake chip
([`tests/test_epd_scan.c`](../tests/test_epd_scan.c)).

The game uses **2 frames × 6 pulses**: each pixel gets six pulses, one per scan. On the device that gives about
17.8 scans per second with a single ball in play, so one scan cycle is about 56 ms (40 ms of drive plus the time to send
the rows). A pixel shows first ink about 0.1 s after the game draws it and is fully dark after about 0.39 s. (These were
measured before the byte narrowing of section 4, which brought full dark with one ball to about 0.29 s.)

![Timeline: refresh queue vs per-pixel scans](media/timeline.svg)

The timeline shows three pixels that turn black at 0, 60 and 200 ms. With a refresh queue, pixel B waits for A's
refresh and pixel C waits for B's: the queue grows, and each change appears all at once, late. With scans, every change
starts darkening within one scan cycle, and all three darken side by side. A single pixel is not finished sooner (six
pulses take longer than one 183 ms waveform), but nothing waits. For a moving object that is what matters: its new
position starts to appear about 18 times a second, in small steps, while the place it left fades out.

## 3. Keeping the moving ball dark

A scan only darkens a pixel by one pulse. A pixel reaches full black only if the ball stays on it for all six scans.
If the ball moves on earlier, the pixel's target becomes white again and it is driven back before it ever got dark.

That gives a simple budget, written down in [`src/game/game.h`](../src/game/game.h): a ball of size *S* pixels moving
*v* pixels per scan covers each pixel for about *S / v* scans, so with a budget of *P* pulses the ball is fully dark
only while

&nbsp;&nbsp;&nbsp;&nbsp;*v* ≤ *S* / *P*, where *v* = speed (px/s) ÷ scans per second.

For the game's 12 px ball and 6 pulses that is 2 px per scan, or about 36 px/s at 18 scans/s. The rule is also
optimistic: the leading edge of the ball has always just arrived and has had no pulses yet.

The game deliberately runs faster than that. A stage starts at 50 to 60 px/s depending on the zone (later laps start
faster, up to 70), the ball speeds up by 2 px/s every 6 paddle hits, and it is capped at 75 px/s, which is 2.8 to
4.2 px per scan. The unattended demo runs faster still, 70 up to 105 px/s, because a viewer passing by should see the
game move (decision D37). Slower would make the
game drag: even at 50–60 px/s a round trip from the paddle to the bricks takes about 7 s. So the ball is not fully
black at game speed. The PC simulator puts numbers on that trade-off:

![Ball darkness vs speed on the simulated panel](media/sweep.svg)

The chart is the output of `inkpulse_headless sweep --scans 18 --pulses 6`: a synthetic ball bouncing at 30° from
vertical, with the mean ink of the ball's own pixels sampled right after every scan (100 % = fully black, leading edge
included). For the 12 px ball the mean ink falls from 66 % at 25 px/s to 42 % at 50 px/s, 31 % at 75 px/s and 22 % at
120 px/s; the share of its pixels that are fully black falls from 36 % at 25 px/s to 1 % at 50 px/s. There is no cliff
at 75 px/s; the 75 px/s cap is a recorded choice (decision D15) to keep the ball dark while still letting the game
speed up. The smaller balls in the chart show why the ball is 12 px: a smaller ball spends less time on each pixel and
is fainter at every speed. Shots were sized the same way (4×14 px at 70 px/s, mean ink 38 % in the simulator against
42 % for the ball at 50 px/s).

The simulator is a simple linear model (one pulse = one equal step of grey). It is useful for comparing choices, not
for predicting exactly how dark the panel looks; the photos from the device are the final check.

The grey curve is the same 12 px ball at 9 scans per second. At that rate a 50 px/s ball moves 5.6 px per scan and
reaches only 26 % mean ink. That is roughly where the driver started, and it is why the next step was needed.

## 4. Banded scans

Every scan has to send the bits of the rows it drives to the controller over SPI, both RAM planes, at an estimated
0.32 ms per logical row (a full screen takes 79.7 ms). The first version wrote one window that could only grow during
a batch of scans. A ball near the bricks and a paddle at the bottom kept the window open over almost the whole screen:
on average 202 of 240 rows per scan.

There is a twist that decides which rows must be written. After each differential refresh the controller swaps its two
RAM planes. A row that had driven pixels in the last scan therefore holds the bits pointing the other way and must be
rewritten even if nothing in it changed. A row whose pixels are all stopped holds equal bits on both planes, which the
swap leaves unchanged.

So a scan writes only:

- rows that contain pixels with pulses left, plus
- rows that were driven in the previous scan,

sent as up to 8 separate runs of rows (for example a ball band and a paddle band) before one activation. When all
counters reach zero, the rows touched since the last sync are rewritten with the plain picture on both planes. The
invariant, checked against the fake chip: before and after every scan, no pixel outside the rows being written has
differing plane bits.

Measured on the device, both with the earlier 2 × 4 shape:

| | One growing window | Banded scans |
|---|---|---|
| Rows written per scan (average) | 202 | 29 |
| Scans per second | ~7.8 | ~18.4 |
| First ink (median) | 201 ms | 96 ms |
| Full dark (median) | 523 ms | 257 ms |

The game's 2 × 6 shape, chosen afterwards (next section), ran at about 17.8 scans per second with full dark after about
0.39 s with full-width rows; narrowing each run to its bytes (below) made it faster again.

### Narrowing each run to the bytes that drive

Rows were still written at full width: 100 bytes per panel row, two panel rows per logical row, both planes — 400 bytes
per logical row even for a 12 px ball. Now each run is a rectangle covering only the bytes that are driving plus those
that drove in the previous scan, written with its own RAM X window. Only driven bytes ever hold differing plane bits, so
this is safe whether the controller swaps the planes over the whole RAM or only inside the last window (the fake chip
checks both). Objects that share rows but sit far apart, like two balls, still share one rectangle as wide as both.

Measured on the device in the demo (up to three balls, items, shots; 2 × 6 shape), same load before and after
(about 76–79 rows per scan):

| | Full-width rows | Driven bytes only |
|---|---|---|
| Bytes written per scan (average) | ~30,000 | 8,570 |
| Scans per second | ~13–14 | ~19 |
| Full dark (median / p95) | 627 / 822 ms | 340 / 440 ms |
| Present to visible (median / p95) | 171 / 232 ms | 90 / 120 ms |

With one ball in hand play the gain is larger: 1,068 bytes per scan, full dark median 285 ms (p95 323 ms) instead of
about 370 ms, present to visible median 74 ms.

The scan rates are estimates from scan counts over play time minus the stops; the demo scenes are random, so the two
runs are comparable but not identical.

## 5. Ghosting and cleaning at natural stops

Short waveforms leave small errors behind: a pixel driven to white is not quite as white as one cleaned by a full
refresh, and black to white is the weaker direction on this panel. The driver's normal policy (built for sparse, occasional
updates) deals with that by refreshing often. In a game that is unbearable: in a 5.8-minute test run the normal policy
made 280 factory partial refreshes, one every ~1.2 s, each freezing the picture for about half a second, plus a
full-screen flash about every 35 s.

The game therefore switches the driver into a **game mode**:

- No factory partial refresh for big changes; they are drawn with scans like everything else.
- No idle wash. A wash re-drives every pixel in the rows that were touched. Washing the same rows over and over
  left permanent marks on a panel (after 36 washes in a row), which not even a full refresh removed.
- Cleaning is one **factory full refresh** (which is DC-balanced) at a **natural stop**: when the ball is lost, a stage
  is cleared, the game is paused, or the game is over; in STARFALL, during the bonus count between waves; in INKWELL,
when the ball reaches the goal, falls into a hole or runs out of time. The player is waiting at those moments anyway; the "TAP TO …"
  hint is drawn after the refresh, so the slow first update that follows a full refresh happens while the player is
  still waiting.
- A backstop: if no clean happened for 10 minutes, the driver does a full refresh anyway. The game asks for a break
  at 8 minutes so the backstop does not fire in the middle of play.

How long can play go without a clean? These were the tests, each one run on one unit at room temperature:

- **Gap test** (driver before banding, 2 × 4 shape): the firmware froze itself after 1, 2, 4 and 8 minutes without
  any full refresh so the panel could be photographed. No visible ghosting at any of them, even in the paddle row that
  had been redrawn hundreds of times.
- **After banding** (still 2 × 4): faint grey appeared where black had turned white, from about 1 minute on. The
  likely reason is that the four pulses now arrived within ~0.25 s instead of ~0.5 s.
- **Scan shape A/B** (2-minute rounds from a full refresh): 2 × 4 showed that grey, 2 × 5 almost none, **2 × 6 none**,
  at 17.8 scans per second. The game uses 2 × 6. A settled pixel that changes gets the same number of pulses either way. A pixel reversed
  while still being driven (a ball passing over it) gets a full budget the other way, which tilts its pulse count toward
  white; giving back only the pulses it had received was tried and left grey trails, because black to white is the
  weaker direction on this panel (D30). The full refresh at every stop clears the excess.
- **Stage tour** (2 × 6, up to three balls, 120 s since the last full refresh on each of eight background patterns):
  no grey trails where balls crossed the patterns; faint vertical bands under the lanes the shots kept using and faint
  smudges in the paddle row, both gone after the next full refresh.
- **Demo soak** (~33 minutes): 32 full refreshes, one per cleared stage, none during play; no driver errors.

In practice a stage takes about 2.5 minutes on average (demo player, PC) and a lost ball cleans the panel sooner, so
the 10-minute backstop rarely matters.

## 6. The game side

The game cores (`src/game/` for INKPULSE, `src/starfall/` for STARFALL, `src/inkwell/` for INKWELL) are plain C with no
hardware headers, and they never wait for the panel. All three run in the same device loop (`targets/sticky/main/app_loop.c`):

- **Fixed-step physics at 200 Hz**, in fixed point, independent of how fast the panel refreshes. The device
  loop wakes every 20 ms, runs as many ticks as are due, draws the frame and presents it.
- **Whole frames, diffed into rectangles.** The core draws a complete 400×240 1-bit frame each time. The device
  compares it with the previous one (`fb_dirty_rects`) and passes at most 8 changed rectangles to
  `hal_display_present(fb, rects, n)`.
- **`present` returns at once.** The driver copies the changed rows into a shadow buffer and hands them to its own
  refresh task. Presents that arrive while a scan is running are merged into the next one, and only pixels whose target
  actually changed get new counters, so presenting often does not restart pixels that are
  already on their way.
- The 400×240 picture is doubled to the panel's 800×480 by the driver.

The game's timing never depends on the panel, and the panel's timing never depends on the game. That also makes it
possible to run the same core against a simulated panel.

### Many small movers: STARFALL

STARFALL puts up to nine or ten falling meteors, their trails, shells and burst rings on the screen at once, and each
one widens the bands a scan has to write. Two things keep it fast. A shell is drawn as its head only: with a dotted
trail behind it, a fast shell kept a tall diagonal strip driven and made scans about 2.7 times bigger in the PC model
(decision D33). The other is the narrowing above: each band is written only as wide as the bytes that drive, though
objects that share rows still share one rectangle, so the bytes per scan grow with the number of movers.

Measured on the device in the demo, by wave:

| Wave | Scans per second | Bytes per scan | Tap to visible (median / p95) |
|---|---|---|---|
| 1–3 | 18–20 | 1.3–3 KB | 75–82 / 89–119 ms |
| 6–8 | ~15 | 10.5–11.7 KB | 72–88 / 85–141 ms |
| 9 | 13.0 | 14.6 KB | 133 / 163 ms |

Through wave 8 a tap shows within about 0.1 s; the busiest wave before a game over is slower.

### Tilt input

The board has an accelerometer (an ST LSM6DS3TR-C, driver
[`bsp/accel_lsm6.c`](../targets/sticky/main/bsp/accel_lsm6.c)). Games that use it read it once per 20 ms loop and turn
gravity into a signed rate per axis in plain C ([`src/game/tilt.c`](../src/game/tilt.c), tested on the PC). The details
are in [plan.md](plan.md) §14; in short:

- **Jolt gate.** A tap or a button press shakes the unit. A sample whose size is far from 1 g (outside 0.75–1.25 g) is
  dropped, and so are the next 150 ms of samples.
- **Low-pass** filter with an 80 ms time constant.
- **Re-zero at every stop.** Outside play (ready, pause, breaks) the current pose is taken as level, so the angle the
  player holds at the start tap counts as level.
- **Dead zone.** Below 60 mg (about 3.4°) the rate is zero; it is full at 350 mg (about 20°). A unit lying still must
  not move anything: a paddle that crept one pixel a second would keep the paddle rows scanning. A PC test feeds ten
  minutes of noisy still samples and expects no movement.
- **Pitch as an angle.** Held upright, the y axis already reads close to 1 g, so the raw y offset gave lopsided rates
  (126 one way and −330 the other for ±15°). The forward/back axis is therefore the angle turned about the screen's x
  axis, computed from y and z, which is the same both ways from any pose.

INKPULSE uses tilt as **velocity** for the paddle: the rate sets the paddle's speed, up to 240 px/s, and a touch wins
over tilt. A unit on its stand played by touch never sees the paddle move by itself, so no menu option is needed; the
demo ignores tilt. Measured on the device while played by tilt: 50 sensor reads per second, 32.9 rows per scan on
average against 34.5 in touch play, so tilt play costs the panel about the same as touch play.

### One ball on a still maze: INKWELL

INKWELL should be the lightest load of the three: walls, holes and the goal never move, and only a 12 px ball rolls over them.
Tilt gives the ball an acceleration (up to 300 px/s² at full tilt) rather than a speed, with rolling friction and a cap
of 90 px/s, so the ball has weight; walls bounce it back at 40 % of its speed, and a hole pulls the ball in near its
edge and takes it when the ball's centre is over it. Design: [plan.md](plan.md) §15. What keeps the panel quiet:

- **Static ink costs nothing.** The maze is drawn once by the stop's full refresh. At the goal the next stage is loaded
  at once, so the same full refresh that cleans the panel also draws the next maze; nothing of it has to be drawn by
  scans.
- **One mover.** Erasing behind the ball is the same black to white as the INKPULSE ball, which showed no marks in the
  gap tests (section 5).
- **Rest snaps to zero.** With no tilt, a ball slower than 3 px/s stops exactly, and a slow push into a wall (the unit
  tilted towards it) stops dead instead of bouncing. A ball at rest on a level board, or pressed against a wall, then
  drives no pixels: sensor noise cannot make it jitter by one pixel and keep its rows scanning. PC tests check both.
- **Wall clicks scaled by impact speed.** The buzzer plays one short note per hit, louder, higher and longer the faster the
  ball hits, and nothing below 12 px/s, so a ball sliding along a wall does not buzz.
  The sound costs the panel nothing.

The PC scan model with a wandering player estimates about 24 scans per second while the ball rolls, about 26 rows and
750 bytes per scan on average, and about 70 ms on average from present to ink [estimates, plan.md §15] — lighter than one
ball in INKPULSE. The device check (2026-11-26) passed by eye, with no logs, so INKWELL's load on the device is **not
measured** yet.

## 7. Try it without hardware

The PC build (CMake, plus SDL3 for the playable version) includes an e-ink simulator
([`targets/pc/eink_sim.c`](../targets/pc/eink_sim.c)) that models the per-pixel scans: a fixed scan rate, a pulse
budget per changed pixel, one step of grey per pulse, and a residue left by every erase.

- In the SDL game, press **E** to see the game through the simulator, and **1** / **2** to switch between 9 and 18
  scans per second (start with `--sim`; `--scans N --pulses P` set the scan rate and the pulse budget).
- `inkpulse_headless sweep` prints the darkness table behind the chart above; `shots` does the same for shots.
- `inkpulse_headless play --seconds N --out DIR --every MS` lets the computer player play the real game through the
  simulator and writes the target and simulated frames; [`tools/make_sim_gif.py`](../tools/make_sim_gif.py) turns them
  into the animation at the top of this page.
- STARFALL and INKWELL have their own PC games (`starfall`, `inkwell`; in `inkwell` the mouse's offset from the window
  centre or the arrow keys tilt the board) and headless runs that print the scan load from the same driver model; see
  the [README](../README.md).

## 8. If you try this on your own panel

Custom waveforms can damage an e-paper panel, and nothing in the controller stops you. The code here has these rules
built in; a reimplementation has to keep them itself:

- **Load waveforms only into volatile memory.** On the SSD1677 that is command `0x32`. Never send `0x30`, which
  programs the controller's one-time-programmable memory: a mistake there cannot be undone.
- **Leave the drive voltages alone.** This driver keeps the controller's own gate, source and VCOM values; its own
  waveform table only chooses which of those voltages a pixel gets in each frame, for how many frames and at what frame rate.
- **Keep a safety full refresh.** A factory full refresh is DC-balanced and clears what short pulses leave behind. Defer
  it to a natural stop, but never disable it.
- **Don't wash the same rows over and over.** Repeated washes of the same rows left permanent marks on this panel
  (section 5); clean with the factory full refresh instead.
- **Expect this panel only.** The waveform and command order were measured on one unit at 25–30 °C. A different panel,
  controller revision or temperature needs its own measurements; start on a panel you can afford to lose.

## 9. Limits

- **One bit per pixel.** Pixels are black or white; in-between greys appear only as a side effect of motion.
- **One panel model, one unit.** Every number here comes from one E1005 with an SSD1677 controller, indoors at room
  temperature. Units with the newer SSD2677 controller (Seeed's from about November 2026) have no waveform write, so no
  scans: the firmware shows a notice there instead of the games.
- **Busy scenes are slower.** Every moving object widens what a scan writes. With three balls, items and shots the
  INKPULSE demo runs at about 19 scans per second, full dark median 0.34 s (section 4); the stage tour, measured before
  the byte narrowing, saw 10–14 scans per second and 0.5–0.86 s, from the moving objects, not the background patterns.
  STARFALL's busiest wave runs at about 13 (its section).
- **Black to white is weaker** than white to black, so erased areas are the first place faint marks show up.
- **Long-term wear is unknown.** The driver only loads waveforms into volatile memory, leaves the drive voltages at the controller's values and keeps a
  full refresh as a safety net, but a game drives the panel far harder than normal use, and what that does over months
  has not been tested. The demos that take turns on an idle unit stop after 30 minutes (decision D46).
- **A demo, not a library.** The driver is written for this board and these games. It shows that the approach works; it
  is not a general-purpose e-paper library.
