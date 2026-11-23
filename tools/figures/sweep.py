# Generates docs/media/sweep.svg from `inkpulse_headless sweep` output (copied below). Usage: python3 tools/figures/sweep.py docs/media/sweep.svg
import sys
out = sys.argv[1]
speeds = [25, 40, 50, 60, 75, 90, 120]
d18 = {8: [53,37,31,27,23,21,19], 10: [60,44,37,32,27,24,21], 12: [66,51,42,37,31,28,22]}  # --scans 18 --pulses 6
d9_12 = [42,30,26,23,20,19,16]                                                               # --scans 9 --pulses 6, 12 px
W, H = 900, 490
L, R, T, B = 80, 760, 80, 430
def x(v): return L + (R-L) * v / 130.0
def y(p): return B - (B-T) * p / 80.0
s = []; a = s.append
a(f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" width="{W}" height="{H}" font-family="Helvetica, Arial, sans-serif" font-size="13">')
a(f'<rect width="{W}" height="{H}" fill="#ffffff"/>')
a('<text x="20" y="28" font-size="16" font-weight="bold" fill="#111111">Ball darkness on the simulated panel vs. speed (18 scans/s, 6 pulses)</text>')
a('<text x="20" y="47" fill="#555555">Mean ink of the ball\'s pixels right after each scan, 100 % = black. From inkpulse_headless sweep; grey curve: the same ball at 9 scans/s.</text>')
# game band
a(f'<rect x="{x(50):.1f}" y="{T}" width="{x(75)-x(50):.1f}" height="{B-T}" fill="#eeeeee"/>')
a(f'<text x="{(x(50)+x(75))/2:.1f}" y="{T+16}" text-anchor="middle" fill="#333333">game speeds</text>')
a(f'<text x="{(x(50)+x(75))/2:.1f}" y="{T+32}" text-anchor="middle" fill="#333333">50–75 px/s</text>')
# grid + axes
for p in range(0, 81, 20):
    a(f'<line x1="{L}" y1="{y(p):.1f}" x2="{R}" y2="{y(p):.1f}" stroke="#e0e0e0"/>')
    a(f'<text x="{L-8}" y="{y(p)+4:.1f}" text-anchor="end" fill="#333333">{p} %</text>')
for v in range(0, 121, 20):
    a(f'<line x1="{x(v):.1f}" y1="{B}" x2="{x(v):.1f}" y2="{B+5}" stroke="#333333"/>')
    a(f'<text x="{x(v):.1f}" y="{B+20}" text-anchor="middle" fill="#333333">{v}</text>')
a(f'<line x1="{L}" y1="{B}" x2="{R}" y2="{B}" stroke="#333333"/>')
a(f'<text x="{(L+R)/2}" y="{B+42}" text-anchor="middle" fill="#333333">ball speed (px/s); at 18 scans/s, 18 px/s = 1 px per scan</text>')
# rule of thumb line: 12 px / 6 pulses = 2 px/scan = 36 px/s at 18 scans/s
a(f'<line x1="{x(36):.1f}" y1="{T}" x2="{x(36):.1f}" y2="{B}" stroke="#555555" stroke-dasharray="2 3"/>')
a(f'<text x="{x(36)-6:.1f}" y="{T+16}" text-anchor="end" fill="#333333">36 px/s = 2 px/scan:</text>')
a(f'<text x="{x(36)-6:.1f}" y="{T+32}" text-anchor="end" fill="#333333">12 px ball could get</text>')
a(f'<text x="{x(36)-6:.1f}" y="{T+48}" text-anchor="end" fill="#333333">all 6 pulses</text>')
def line(vals, dash, width, color, label, marker):
    pts = " ".join(f"{x(v):.1f},{y(p):.1f}" for v, p in zip(speeds, vals))
    a(f'<polyline points="{pts}" fill="none" stroke="{color}" stroke-width="{width}"' + (f' stroke-dasharray="{dash}"' if dash else '') + '/>')
    for v, p in zip(speeds, vals):
        if marker == "dot":
            a(f'<circle cx="{x(v):.1f}" cy="{y(p):.1f}" r="4" fill="{color}" stroke="#ffffff" stroke-width="1.5"/>')
        else:
            a(f'<rect x="{x(v)-3.5:.1f}" y="{y(p)-3.5:.1f}" width="7" height="7" fill="#ffffff" stroke="{color}" stroke-width="1.5"/>')
    a(f'<text x="{x(120)+10:.1f}" y="{y(vals[-1])+4:.1f}" fill="#111111">{label}</text>')
line(d18[12], None, 2.5, "#111111", "12 px (game ball)", "dot")
line(d18[10], "6 3", 2, "#555555", "", "dot")
line(d18[8], "2 3", 2, "#555555", "", "dot")
line(d9_12, "8 4", 2, "#999999", "", "sq")
# direct labels on the left end
a(f'<text x="{x(25)-8:.1f}" y="{y(66)+4:.1f}" text-anchor="end" fill="#111111">12 px</text>')
a(f'<text x="{x(25)-8:.1f}" y="{y(60)+4:.1f}" text-anchor="end" fill="#333333">10 px</text>')
a(f'<text x="{x(25)-8:.1f}" y="{y(53)+4:.1f}" text-anchor="end" fill="#333333">8 px</text>')
a(f'<text x="{x(25)-8:.1f}" y="{y(42)+4:.1f}" text-anchor="end" fill="#777777">12 px, 9 scans/s</text>')
a(f'<text x="{x(120)+10:.1f}" y="{y(16)+4:.1f}" fill="#777777">12 px, 9 scans/s</text>')
a('</svg>')
open(out, "w").write("\n".join(s) + "\n")
