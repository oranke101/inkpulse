# Generates docs/media/timeline.svg (schematic, times to scale). Usage: python3 tools/figures/timeline.py docs/media/timeline.svg
import sys
out = sys.argv[1]
W, H = 900, 495
X0, X1 = 150, 870          # plot x range
TMAX = 620.0
def x(t): return X0 + (X1 - X0) * t / TMAX
s = []
a = s.append
a(f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" width="{W}" height="{H}" font-family="Helvetica, Arial, sans-serif" font-size="13">')
a(f'<rect width="{W}" height="{H}" fill="#ffffff"/>')
a('<defs><pattern id="wait" width="6" height="6" patternUnits="userSpaceOnUse" patternTransform="rotate(45)"><rect width="6" height="6" fill="#ffffff"/><line x1="0" y1="0" x2="0" y2="6" stroke="#999999" stroke-width="2"/></pattern></defs>')
a('<text x="20" y="28" font-size="16" font-weight="bold" fill="#111111">Three pixels turn black at 0, 60 and 200 ms</text>')
a('<text x="20" y="47" fill="#555555">Schematic; time to scale from measured values (DU refresh 183 ms; scan cycle ~56 ms at 17.8 scans/s).</text>')
changes = {"A": 0, "B": 60, "C": 200}
def axis(y):
    a(f'<line x1="{X0}" y1="{y}" x2="{X1}" y2="{y}" stroke="#333333"/>')
    for t in range(0, 601, 100):
        a(f'<line x1="{x(t):.1f}" y1="{y}" x2="{x(t):.1f}" y2="{y+5}" stroke="#333333"/>')
        a(f'<text x="{x(t):.1f}" y="{y+19}" text-anchor="middle" fill="#333333">{t} ms</text>')
def change_mark(t, y):
    a(f'<path d="M{x(t):.1f},{y-16} l-5,-8 h10 z" fill="#111111"/>')
# --- lane 1: refresh queue
y0 = 90
a(f'<text x="20" y="{y0-12}" font-size="14" font-weight="bold" fill="#111111">Refresh queue</text>')
a(f'<text x="160" y="{y0-12}" fill="#555555">one waveform per update; a change that arrives meanwhile waits for the next one</text>')
du = 183
refresh = {"A": (0, du), "B": (du, 2*du), "C": (2*du, 3*du)}
for i, p in enumerate("ABC"):
    y = y0 + 12 + i * 34
    a(f'<text x="20" y="{y+15}" fill="#111111">pixel {p}</text>')
    t0 = changes[p]; r0, r1 = refresh[p]
    change_mark(t0, y + 12)
    if r0 > t0:
        a(f'<rect x="{x(t0):.1f}" y="{y}" width="{x(r0)-x(t0):.1f}" height="20" fill="url(#wait)" stroke="#999999"/>')
    a(f'<rect x="{x(r0):.1f}" y="{y}" width="{x(r1)-x(r0):.1f}" height="20" fill="#bbbbbb" stroke="#555555"/>')
    a(f'<rect x="{x(r1):.1f}" y="{y}" width="{x(TMAX)-x(r1):.1f}" height="20" fill="#111111"/>')
axis(y0 + 12 + 3*34 + 4)
# --- lane 2: per-pixel scans
y1 = 290
a(f'<text x="20" y="{y1-12}" font-size="14" font-weight="bold" fill="#111111">Per-pixel scans</text>')
a(f'<text x="160" y="{y1-12}" fill="#555555">a change joins the next scan; each scan gives every armed pixel one pulse (6 in all)</text>')
per = 1000/17.8
for k in range(int(TMAX/per)+1):
    a(f'<line x1="{x(k*per):.1f}" y1="{y1}" x2="{x(k*per):.1f}" y2="{y1+12+3*34-10}" stroke="#dddddd"/>')
for i, p in enumerate("ABC"):
    y = y1 + 12 + i * 34
    a(f'<text x="20" y="{y+15}" fill="#111111">pixel {p}</text>')
    t0 = changes[p]
    change_mark(t0, y + 12)
    k0 = 0
    while k0 * per < t0 - 1e-6: k0 += 1
    if k0*per > t0:
        a(f'<rect x="{x(t0):.1f}" y="{y}" width="{x(k0*per)-x(t0):.1f}" height="20" fill="url(#wait)" stroke="#999999"/>')
    for n in range(6):
        ts = (k0+n)*per
        g = int(235 - (n+1) * (235-17) / 6)
        a(f'<rect x="{x(ts):.1f}" y="{y}" width="{x(ts+per)-x(ts):.1f}" height="20" fill="#{g:02x}{g:02x}{g:02x}" stroke="#ffffff" stroke-width="1"/>')
    tend = (k0+6)*per
    if tend < TMAX:
        a(f'<rect x="{x(tend):.1f}" y="{y}" width="{x(TMAX)-x(tend):.1f}" height="20" fill="#111111"/>')
axis(y1 + 12 + 3*34 + 4)
# legend
ly = 472
a(f'<path d="M{20+5},{ly+4} l-5,-8 h10 z" fill="#111111"/><text x="34" y="{ly+4}" fill="#333333">picture changes</text>')
a(f'<rect x="160" y="{ly-10}" width="28" height="16" fill="url(#wait)" stroke="#999999"/><text x="196" y="{ly+3}" fill="#333333">waiting</text>')
a(f'<rect x="270" y="{ly-10}" width="28" height="16" fill="#bbbbbb" stroke="#555555"/><text x="306" y="{ly+3}" fill="#333333">refresh running (pixel looks unfinished)</text>')
for n in range(6):
    g = int(235 - (n+1) * (235-17) / 6)
    a(f'<rect x="{580+n*10}" y="{ly-10}" width="10" height="16" fill="#{g:02x}{g:02x}{g:02x}"/>')
a(f'<text x="648" y="{ly+3}" fill="#333333">pulse 1 … 6</text>')
a(f'<rect x="740" y="{ly-10}" width="28" height="16" fill="#111111"/><text x="776" y="{ly+3}" fill="#333333">black</text>')
a('</svg>')
open(out, "w").write("\n".join(s) + "\n")
