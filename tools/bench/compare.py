#!/usr/bin/env python3
"""Compares two PluginBench folders: compare.py <before> <after> [--speed]
Sound: how far apart the outputs are (exact, or the difference in dB below the signal). Where the latency has changed, the
two are first lined up by the latency each one reports."""
import csv, glob, math, os, sys
import numpy as np

def table(folder, pattern):
    rows = {}
    for f in sorted(glob.glob(os.path.join(folder, pattern))):
        for r in csv.DictReader(open(f)): rows[r['scenario']] = r
    return rows

a, b = sys.argv[1:3]
limit = float(sys.argv[sys.argv.index('--limit') + 1]) if '--limit' in sys.argv else -120.0
bad = 0
if '--speed' in sys.argv:
    x, y = table(a, 'speed.csv'), table(b, 'speed.csv')
    logs = []; ta = tb = 0
    for k in x:
        if k not in y: continue
        p, q = float(x[k]['percent']), float(y[k]['percent'])
        ta += p; tb += q; logs.append(math.log(q / p))
        if '-v' in sys.argv: print(f"  {k:40s} {p:8.3f} % -> {q:8.3f} %   {100 * (q / p - 1):+6.1f} %   longest {float(x[k]['longest_us']):7.1f} -> {float(y[k]['longest_us']):7.1f} us")
    print(f"{len(logs)} setups: sum {ta:.2f} -> {tb:.2f} ({100 * (tb / ta - 1):+.1f} %), typical {100 * (math.exp(sum(logs) / len(logs)) - 1):+.1f} %, "
          f"least improved {100 * (math.exp(max(logs)) - 1):+.1f} %")
    sys.exit(0)
x, y = table(a, 'sound*.csv'), table(b, 'sound*.csv')
exact = 0; worst = (-999.0, '')
for k in x:
    if k not in y: print('MISSING', k); bad += 1; continue
    if x[k]['latency'] != y[k]['latency']: print(f"latency {k}: {x[k]['latency']} -> {y[k]['latency']}")
    name = k.replace('/', '-').replace(':', '-') + '.f32'
    p = np.fromfile(os.path.join(a, name), np.float32).astype(np.float64); q = np.fromfile(os.path.join(b, name), np.float32).astype(np.float64)
    if len(p) != len(q): print('LENGTH', k); bad += 1; continue
    late = int(x[k]['latency']) - int(y[k]['latency'])
    if late:
        n, p, q = int(x[k]['samples']), p.reshape(int(x[k]['channels']), -1), q.reshape(int(y[k]['channels']), -1)
        p, q = (p[:, late:], q[:, :n - late]) if late > 0 else (p[:, :n + late], q[:, -late:])
        p, q = p.ravel(), q.ravel()
    if not (np.isfinite(p).all() and np.isfinite(q).all()): print('NOT FINITE', k); bad += 1; continue
    if np.array_equal(p, q): exact += 1; continue
    peak = max(np.abs(p).max(), 1e-9); rms = math.sqrt(np.mean(p * p)) + 1e-12; d = p - q
    rel = 20 * math.log10(math.sqrt(np.mean(d * d)) / rms + 1e-12); top = 20 * math.log10(np.abs(d).max() / peak + 1e-12)
    if rel > worst[0]: worst = (rel, k)
    if rel > limit or '-v' in sys.argv: print(f"{'DIFFERENT' if rel > limit else 'within   '} {k:40s} difference {rel:7.1f} dB, largest {top:7.1f} dB")
    bad += rel > limit
print(f"{len(x)} setups: {exact} bit for bit the same, {len(x) - exact - bad} within {limit:g} dB (largest difference {worst[0]:.1f} dB, {worst[1]}), {bad} DIFFERENT")
sys.exit(1 if bad else 0)
