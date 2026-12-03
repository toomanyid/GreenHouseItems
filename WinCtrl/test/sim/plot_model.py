#!/usr/bin/env python3
# house_model의 csv 출력을 SVG 그래프로 (외부 라이브러리 없음)
#   /tmp/hm csv 4 1 > s4.csv && python3 test/sim/plot_model.py s4.csv s4.svg "4 바람 + 구름"
import csv, sys

src, dst = sys.argv[1], sys.argv[2]
title = sys.argv[3] if len(sys.argv) > 3 else src
rows = [r for r in csv.DictReader(open(src))]
h = [float(r['h']) for r in rows]
col = lambda k: [float(r[k]) for r in rows]
x0, x1 = 5.0, 20.0
W, PH, L, R, T0 = 960, 150, 60, 20, 40
panels = [
    ('온도 (℃): 실제, 설정, 밴드 −0.5~+2, 외기 참/추정', [('T', '#c0392b'), ('Tset', '#555'), ('tout', '#7fb3d5'), ('tout_est', '#1f618d')], 'band'),
    ('평균 개도 u', [('u', '#27ae60')], None),
    ('일사 효과 α·S: 참 / 추정', [('aS', '#f5b041'), ('aS_est', '#9c640c')], None),
    ('환기 효율 b: 참 / 추정', [('b', '#a9cce3'), ('b_est', '#1a5276')], None),
    ('필요 냉각량 Q* (℃/분)', [('Q', '#8e44ad')], 'zero'),
]
out = ['<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" font-family="sans-serif" font-size="12">' % (W, T0 + len(panels) * (PH + 30) + 20),
       '<rect width="100%" height="100%" fill="white"/>', '<text x="%d" y="24" font-size="16">%s</text>' % (L, title)]
idx = [i for i, t in enumerate(h) if x0 <= t <= x1]
for p, (name, series, extra) in enumerate(panels):
    top = T0 + p * (PH + 30) + 20
    vals = [float(rows[i][k]) for k, _ in series for i in idx]
    if extra == 'band':
        vals += [float(rows[i]['Tset']) - 0.5 for i in idx] + [float(rows[i]['Tset']) + 2 for i in idx]
    if extra == 'zero': vals.append(0)
    lo, hi = min(vals), max(vals)
    if hi - lo < 1e-6: hi = lo + 1
    pad = (hi - lo) * 0.05; lo -= pad; hi += pad
    X = lambda t: L + (t - x0) / (x1 - x0) * (W - L - R)
    Y = lambda v: top + PH - (v - lo) / (hi - lo) * PH
    out.append('<text x="%d" y="%d">%s</text>' % (L, top - 6, name))
    out.append('<rect x="%d" y="%d" width="%d" height="%d" fill="none" stroke="#ccc"/>' % (L, top, W - L - R, PH))
    for t in range(int(x0), int(x1) + 1):
        out.append('<line x1="%.1f" y1="%d" x2="%.1f" y2="%d" stroke="#eee"/>' % (X(t), top, X(t), top + PH))
        out.append('<text x="%.1f" y="%d" font-size="10" text-anchor="middle" fill="#888">%d</text>' % (X(t), top + PH + 12, t))
    for v in (lo + pad, hi - pad):
        out.append('<text x="%d" y="%.1f" font-size="10" text-anchor="end" fill="#888">%.2f</text>' % (L - 4, Y(v) + 3, v))
    if extra == 'band':
        s0 = float(rows[idx[0]]['Tset'])
        out.append('<rect x="%d" y="%.1f" width="%d" height="%.1f" fill="#d5f5e3" opacity="0.6"/>' % (L, Y(s0 + 2), W - L - R, Y(s0 - 0.5) - Y(s0 + 2)))
    if extra == 'zero':
        out.append('<line x1="%d" y1="%.1f" x2="%d" y2="%.1f" stroke="#999" stroke-dasharray="3,3"/>' % (L, Y(0), W - R, Y(0)))
    for k, c in series:
        pts = ' '.join('%.1f,%.1f' % (X(h[i]), Y(float(rows[i][k]))) for i in idx)
        out.append('<polyline points="%s" fill="none" stroke="%s" stroke-width="1.3"/>' % (pts, c))
out.append('</svg>')
open(dst, 'w').write('\n'.join(out))
