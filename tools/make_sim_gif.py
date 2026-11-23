#!/usr/bin/env python3
"""make_sim_gif.py — the game through the e-ink simulator, as an animated GIF.

Runs `inkpulse_headless play` (the computer player plays the real game through the
simulator in targets/pc/eink_sim.c), takes the frames between --start and
--start + --seconds, and puts each target frame (what the game draws) above the
simulated panel, both scaled 2x with nearest neighbour.

Usage:
    cmake -S . -B build && cmake --build build
    python3 tools/make_sim_gif.py [--headless build/targets/pc/inkpulse_headless]
                                  [--seed 1] [--start 4] [--seconds 8]
                                  [--every 50] [--out docs/media/sim.gif]

Needs Pillow 10.1 or later (ImageFont.load_default(size=...)). The default window
(seed 1, 4-12 s) is the first serve of stage 1: no ball lost, so the simulator
never needs the full refresh it does not model.
Keep --every at 50 ms or less: slower sampling aliases against ~18 scans/s.
"""
import argparse
import glob
import os
import subprocess
import sys
import tempfile

from PIL import Image, ImageDraw, ImageFont

SCALE = 2
GAP = 16       # px between the two panes (after scaling)
LABEL_H = 28   # caption strip above the panes


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--headless", default="build/targets/pc/inkpulse_headless")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--start", type=float, default=4.0, help="first second to keep")
    ap.add_argument("--seconds", type=float, default=8.0, help="length of the clip")
    ap.add_argument("--every", type=int, default=50, help="ms between frames")
    ap.add_argument("--out", default="docs/media/sim.gif")
    a = ap.parse_args()

    total = int(a.start + a.seconds + 1)
    with tempfile.TemporaryDirectory() as tmp:
        subprocess.run([a.headless, "play", "--seconds", str(total), "--seed", str(a.seed),
                        "--out", tmp, "--every", str(a.every)], check=True)
        n = len(glob.glob(os.path.join(tmp, "sim_*.pgm")))
        first = int(a.start * 1000 / a.every)
        last = min(n, first + int(a.seconds * 1000 / a.every))
        if first >= last:
            sys.exit("no frames in the requested window")

        font = ImageFont.load_default(size=16)
        frames = []
        for i in range(first, last):
            fb = Image.open(os.path.join(tmp, "fb_%05d.pbm" % i)).convert("L")
            sim = Image.open(os.path.join(tmp, "sim_%05d.pgm" % i)).convert("L")
            w, h = fb.width * SCALE, fb.height * SCALE
            # stacked, so GitHub shows it at full width without shrinking the 2x panes
            y2 = LABEL_H + h + GAP
            canvas = Image.new("L", (w, y2 + LABEL_H + h), 255)
            canvas.paste(fb.resize((w, h), Image.NEAREST), (0, LABEL_H))
            canvas.paste(sim.resize((w, h), Image.NEAREST), (0, y2 + LABEL_H))
            d = ImageDraw.Draw(canvas)
            d.text((4, 5), "what the game draws (1-bit target)", fill=0, font=font)
            d.text((4, y2 + 5), "simulated panel (18 scans/s, 6 pulses)", fill=0, font=font)
            frames.append(canvas.convert("P"))

    os.makedirs(os.path.dirname(a.out) or ".", exist_ok=True)
    frames[0].save(a.out, save_all=True, append_images=frames[1:], duration=a.every,
                   loop=0, optimize=True)
    print("%s: %d frames, %d KB" % (a.out, len(frames), os.path.getsize(a.out) // 1024))


if __name__ == "__main__":
    main()
