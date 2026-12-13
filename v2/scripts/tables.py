#!/usr/bin/env python3
"""Recomputes the comparison and ablation tables from the per-run CSV files.

Usage (from any directory):
    python3 v2/scripts/tables.py                 # all sessions found
    python3 v2/scripts/tables.py PATH/results.csv [PATH/results.csv ...]

Each CSV has one row per run: dataset, support, alg, rep (-1 = warm-up),
status, mining, total, wall, maxrss_kb, out_sha256, out_count, ...
The measure is `wall`, the wall-clock time of the whole process.
A difference is called resolved when the 95% bootstrap confidence intervals
of the two medians are disjoint.
"""
import csv, os, sys, glob, random, statistics as st, collections

HERE = os.path.dirname(os.path.abspath(__file__))
RES = os.path.join(HERE, '..', 'results')
MFICT = ('mfict', 'mfict8')          # name of the full program in the CSV files
NAMES = {'fpmax': 'FPmax*', 'mafia': 'MAFIA', 'inla': 'INLA-MFP', 'genmax': 'GenMax',
         'fpmfia': 'FP-MFIA', 'lcm': 'LCM'}
ORDER = ['elpais', 'tdt', 'webdocs', 'kosarak', 'chess', 'connect']


def load(path):
    T = collections.defaultdict(list); RSS = collections.defaultdict(list)
    H = collections.defaultdict(set)
    for r in csv.DictReader(open(path)):
        if r['status'] != 'ok' or r['rep'] in ('', '-1'): continue
        wall = r.get('wall') or r.get('wall_s')
        k = (r['dataset'], float(r['support']), r['alg'])
        T[k].append(float(wall)); H[k[:2]].add(r['out_sha256'])
        if r.get('maxrss_kb'): RSS[k].append(float(r['maxrss_kb']) / 1024)
    return T, RSS, H


def ci(v, B=2000):
    rnd = random.Random(1)
    m = sorted(st.median(rnd.choices(v, k=len(v))) for _ in range(B))
    return m[int(.025 * B)], m[int(.975 * B) - 1]


def report(path):
    T, RSS, H = load(path)
    print('\n#', os.path.relpath(path))
    full = next((a for a in MFICT if any(k[2] == a for k in T)), None)
    if full is None: print('no MFI-CT runs'); return
    variants = sorted({k[2] for k in T if k[2].startswith('mfict') and k[2] != full})
    tally = collections.Counter()
    print('dataset support n_mfi hashes mfict_s [ci] | competitors | ratio verdict | variants/mfict')
    for ds in ORDER:
        for s in sorted({k[1] for k in T if k[0] == ds}, reverse=True):
            if (ds, s, full) not in T: continue
            v = T[(ds, s, full)]; m = st.median(v); lo, hi = ci(v)
            comp = sorted((st.median(T[k]), k[2]) for k in T
                          if k[:2] == (ds, s) and not k[2].startswith('mfict'))
            verdict = 'no competitor'; ratio = float('nan')
            if comp:
                l2, h2 = ci(T[(ds, s, comp[0][1])]); ratio = m / comp[0][0]
                verdict = 'faster' if hi < l2 else 'slower' if h2 < lo else 'unresolved'
                tally[(ds, verdict)] += 1; tally[('all', verdict)] += 1
            ctxt = ' '.join(f'{NAMES.get(a, a)}={t:.3f}' for t, a in comp)
            vtxt = ''
            for a in variants:
                if (ds, s, a) in T:
                    l2, h2 = ci(T[(ds, s, a)])
                    star = '*' if hi < l2 or h2 < lo else ''
                    vtxt += f' {a}={st.median(T[(ds, s, a)]) / m:.2f}{star}'
            print(f'{ds} {s} {len(H[(ds, s)])} {m:.3f} [{lo:.3f},{hi:.3f}] | {ctxt} | '
                  f'{ratio:.2f} {verdict} |{vtxt}')
    for ds in ORDER + ['all']:
        t = {v: tally[(ds, v)] for v in ('faster', 'unresolved', 'slower')}
        if sum(t.values()): print(ds, t)


if __name__ == '__main__':
    paths = sys.argv[1:] or sorted(glob.glob(os.path.join(RES, '*', 'results.csv')))
    for p in paths: report(p)
