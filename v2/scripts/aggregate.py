#!/usr/bin/env python3
"""Rebuilds results.csv from every runs/**/meta.json and writes summary.csv
(per dataset, support, algorithm: n, median/min/max total and mining, peak RSS,
95% CI of the median by bootstrap, output hash agreement)."""
import os, sys, json, glob, csv, random, statistics as st
R = sys.argv[1]
rows = []
for mf in glob.glob(R + '/runs/*/*/*/r*/meta.json'):
    m = json.load(open(mf))
    rows.append(m)
for sk in glob.glob(R + '/runs/*/*/*/skipped.json'):
    p = sk.split('/'); rows.append(dict(dataset=p[-4], support=float(p[-3]), alg=p[-2], rep=None,
                                       status='skip', reason=json.load(open(sk))['reason']))
# a run that exits 0 without its timing lines (FPmax* prints "The blocks are used up." and exits 0)
# or whose output differs from the majority hash of its configuration is not a valid run
from collections import Counter
maj = {}
for m in rows:
    if m['status'] == 'ok': maj.setdefault((m['dataset'], m['support']), Counter())[m['out_sha256']] += 1
for m in rows:
    if m['status'] != 'ok': continue
    if m.get('total') is None: m['status'] = 'incomplete'
    elif m['out_sha256'] != maj[(m['dataset'], m['support'])].most_common(1)[0][0]: m['status'] = 'wrong_output'
rows.sort(key=lambda m: (m['dataset'], -float(m['support']), m['alg'], m['rep'] if m['rep'] is not None else -99))
F = ['dataset', 'support', 'alg', 'rep', 'status', 'mining', 'total', 'wall', 'maxrss_kb',
     'out_sha256', 'out_count', 'start_epoch', 'end_epoch', 'host']
with open(R + '/results.csv', 'w', newline='') as f:
    w = csv.writer(f); w.writerow(F)
    for m in rows: w.writerow([m.get(k) for k in F])
hashes = {}
for m in rows:
    if m['status'] == 'ok': hashes.setdefault((m['dataset'], m['support']), set()).add(m['out_sha256'])
def ci(v, B=2000):
    if len(v) < 3: return (None, None)
    random.seed(1); meds = sorted(st.median(random.choices(v, k=len(v))) for _ in range(B))
    return meds[int(0.025 * B)], meds[int(0.975 * B) - 1]
G = {}
for m in rows: G.setdefault((m['dataset'], m['support'], m['alg']), []).append(m)
with open(R + '/summary.csv', 'w', newline='') as f:
    w = csv.writer(f)
    w.writerow(['dataset', 'support', 'alg', 'status', 'n', 'total_median', 'total_ci_lo', 'total_ci_hi',
                'total_min', 'total_max', 'mining_median', 'maxrss_mb', 'out_count', 'hash_agrees_all_algs'])
    for k, ms in sorted(G.items(), key=lambda x: (x[0][0], -float(x[0][1]), x[0][2])):
        ok = [m for m in ms if m['status'] == 'ok' and m['rep'] is not None and m['rep'] >= 0]
        bad = [m['status'] for m in ms if m['status'] != 'ok']
        if not ok:
            w.writerow(list(k) + [bad[0] if bad else 'none', 0] + [''] * 8 + [''])
            continue
        t = [m['total'] for m in ok]; mi = [m['mining'] for m in ok if m['mining'] is not None]
        lo, hi = ci(t)
        w.writerow(list(k) + ['ok' if not bad else 'ok+' + bad[0], len(ok), st.median(t), lo, hi, min(t), max(t),
                              st.median(mi) if mi else '', round(max(m['maxrss_kb'] or 0 for m in ok) / 1024, 1),
                              ok[0]['out_count'], len(hashes[(k[0], k[1])]) == 1])
print(len(rows), 'runs;', 'hash mismatches:', [k for k, v in hashes.items() if len(v) > 1])
