#!/usr/bin/env python3
"""Campaign runner with full traceability.

Usage: bench6.py CONFIG.json OUTROOT [dataset,dataset...]

Interleaved protocol: at each (dataset, support) every program gets one warm-up
run, and then the measured repetitions are run in rounds. Round r runs each
program once, in an order rotated by r, so that no program is always first
and slow drift of the machine is spread over all programs.

For every (dataset, support, algorithm, repetition) it stores, under
OUTROOT/runs/<ds>/<sup>/<alg>/r<NN>/:
  stdout.log   raw stdout+stderr of the program
  meta.json    command, status, times, peak RSS, output SHA-256 and count,
               wall-clock start/end, host
and appends one row to OUTROOT/results.csv. A run whose meta.json exists is
skipped, so an interrupted campaign resumes where it stopped.
Programs run in a local scratch directory; only logs and metadata go to OUTROOT.
"""
import os, sys, json, time, re, math, resource, subprocess, hashlib, csv, threading, socket, shutil

B = os.environ.get('MFICT_BENCH', os.getcwd()); DATA = B + '/data'   # folder with bin/, data/ and work/
NT = {'chess': 3196, 'connect': 67557, 'kosarak': 990002, 'tdt': 8169,
      'elpais': 550, 'webdocs': 1692082}
DENSE = {'chess', 'connect'}
SCRATCH = B + '/work'
CPU = [l.split(':',1)[1].strip() for l in open('/proc/cpuinfo') if l.startswith('model name')][0]


def cmd(alg, ds, sup, out):
    f = f'{DATA}/{ds}.dat'
    abs_sup = str(math.ceil(sup * NT[ds]))
    E = B + '/bin/mfict_eng2'
    V = ['env', 'V3=1', 'V3_LOOKAHEAD=2']; M3 = B + '/bin/mfict3'
    M8 = B + '/bin/mfict8'
    N = B + '/bin/mfict_v2b'   # version-2 defaults compiled in: V3=1 V3_LOOKAHEAD=2 V3_CHECK=8
    if alg == 'mfict': return [N, f, str(sup)]
    if alg == 'mfict_nofhut': return ['env', 'V3_LOOKAHEAD=0', N, f, str(sup)]
    if alg == 'mfict_nodense': return ['env', 'V3_DENSE=2', N, f, str(sup)]
    if alg == 'mfict_lists': return ['env', 'V3_CHECK=4', N, f, str(sup)]
    if alg == 'mfict_count': return ['env', 'V3_RULE=1', N, f, str(sup)]
    if alg == 'mfict_all': return ['env', 'V3_RULE=2', N, f, str(sup)]
    if alg == 'mfict8': return V + ['V3_CHECK=8', M8, f, str(sup)]
    if alg == 'mfict8_nofhut': return ['env', 'V3=1', 'V3_LOOKAHEAD=0', 'V3_CHECK=8', M8, f, str(sup)]
    if alg == 'mfict8_nodense': return V + ['V3_CHECK=8', 'V3_DENSE=2', M8, f, str(sup)]
    if alg == 'mfict8_focus': return V + ['V3_CHECK=4', M8, f, str(sup)]
    if alg == 'mfict8_hyb6': return V + ['V3_CHECK=6', M8, f, str(sup)]
    if alg == 'mfict3': return V + ['V3_CHECK=6', M3, f, str(sup)]
    if alg == 'mfict3_nofhut': return ['env', 'V3=1', 'V3_LOOKAHEAD=0', 'V3_CHECK=6', M3, f, str(sup)]
    if alg == 'mfict3_nodense': return V + ['V3_CHECK=6', 'V3_DENSE=2', M3, f, str(sup)]
    if alg == 'mfict3_focus': return V + ['V3_CHECK=4', M3, f, str(sup)]
    if alg == 'mfict3_index': return V + ['V3_CHECK=0', M3, f, str(sup)]
    if alg == 'mfict_old': return [E, f, str(sup), 'indexed']
    if alg == 'mafia': return [B + '/bin/mafia', '-mfi', repr((int(abs_sup) - 0.5) / NT[ds]), '-ascii', f, out]
    if alg == 'mfict': return [E, f, str(sup), 'indexed']
    if alg == 'mfict_lin': return [E, f, str(sup), 'linear']
    if alg == 'mfict_L11': return [E, f, str(sup), 'indexed', '--index-limit', '11']
    if alg == 'mfict_zeros': return [B + '/bin/mfict_eng_zeros', f, str(sup), 'indexed']
    if alg == 'inla': return [B + '/bin/inla', f, str(sup), out]
    if alg == 'fpmfia': return [B + '/bin/fpmfia', f, str(sup), out]
    if alg == 'fpmax': return [B + '/bin/fpmax', f, abs_sup, out]
    if alg == 'lcm': return [B + '/bin/lcm', 'M_', f, abs_sup, out]
    if alg == 'genmax':
        return [B + '/scripts/genmax_run.sh', f'{DATA}/{ds}.gm.ascii', repr(int(abs_sup) / NT[ds]),
                '1' if ds in DENSE else '0', out]
    raise ValueError(alg)


def g(p, txt):
    m = re.search(p, txt)
    return float(m.group(1)) if m else None


def parse(alg, txt, wall):
    """Returns (mining_seconds, total_seconds) as defined for each program."""
    if alg.startswith('mfict'):
        return g(r'Mining time: ([\d.]+)', txt), g(r'Measured total time: ([\d.]+)', txt)
    if alg in ('inla', 'fpmfia'):
        return g(r'Mining time: ([\d.e-]+)', txt), g(r'Total end-to-end time: ([\d.e-]+)', txt)
    if alg == 'fpmax':
        return g(r'FPMAX_MINING_SECONDS=([\d.]+)', txt), g(r'FPMAX_MEASURED_SECONDS=([\d.]+)', txt)
    if alg == 'genmax':
        # total = tposedb conversion + GenMax process, measured by the wrapper
        c = g(r'GENMAX_CONVERT_SECONDS=([\d.]+)', txt); r = g(r'GENMAX_RUN_SECONDS=([\d.]+)', txt)
        return g(r'GENMAX_MINING_SECONDS=([\d.e+-]+)', txt), (c + r if c is not None and r is not None else None)
    if alg == 'mafia':
        return g(r'Algorithm time:\s+([\d.]+)', txt), wall  # MAFIA prints 2 decimals: total = process wall time
    if alg == 'lcm':
        return None, wall  # LCM reports no internal split: total = process wall time
    return None, None


def metrics(txt):
    d = {}
    for key in ('MAXIMALITY_METRICS', 'SUPPORT_METRICS', 'V3_METRICS', 'V3_FOCUS', 'V3_DENSE', 'V3_RATIO'):
        m = re.search(key + r' (.*)', txt)
        if m:
            for kv in m.group(1).split():
                if '=' in kv:
                    k, v = kv.split('=', 1); d[k] = v
    return d


def canon(alg, wd, out):
    S = []
    p = wd + '/MFI_CTOut.txt' if alg.startswith('mfict') else out
    for l in open(p, errors='ignore'):
        l = l.strip()
        if not l: continue
        if alg == 'genmax' and not re.match(r'^\d', l): continue
        if '->' in l: l = l.split('->', 1)[1]
        l = re.split(r'[:(]', l)[0]
        try:
            it = sorted(map(int, l.split()))
        except ValueError:
            continue
        if it: S.append(' '.join(map(str, it)))
    S.sort()
    return hashlib.sha256('\n'.join(S).encode()).hexdigest(), len(S)


def run(alg, ds, sup, wd, timeout, memgb):
    if os.path.exists(wd): shutil.rmtree(wd)
    os.makedirs(wd)
    out = wd + '/out.txt'; rf = wd + '/rss.txt'
    lim = lambda: resource.setrlimit(resource.RLIMIT_AS, (memgb << 30, memgb << 30))
    c = cmd(alg, ds, sup, out)
    t_start = time.time(); t0 = time.perf_counter()
    p = subprocess.Popen([B + '/bin/memrun', rf] + c, cwd=wd, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, preexec_fn=lim, start_new_session=True)
    killed = [False]
    def k():
        killed[0] = True
        try: os.killpg(p.pid, 9)
        except Exception: pass
    tm = threading.Timer(timeout, k); tm.start()
    o = p.stdout.read()
    _, st, ru = os.wait4(p.pid, 0); tm.cancel()
    rc = os.waitstatus_to_exitcode(st)
    wall = time.perf_counter() - t0
    txt = o.decode('utf8', 'ignore')
    d = dict(cmd=c, start_epoch=t_start, end_epoch=time.time(), wall=wall, rc=rc, log=txt)
    if killed[0]: d['status'] = 'timeout'; return d
    if rc != 0: d['status'] = f'rc{rc}'; return d
    d['status'] = 'ok'
    if alg == 'genmax':
        m = re.search(r'MINSUPPORT is : (\d+)', open(out, errors='ignore').read(4096))
        if not m or int(m.group(1)) != math.ceil(sup * NT[ds]):
            d['status'] = 'bad_threshold'; return d
    if alg == 'mafia':
        m = re.search(r'MinSup:\s+(\d+)', txt)
        if not m or int(m.group(1)) != math.ceil(sup * NT[ds]):
            d['status'] = 'bad_threshold'; return d
    d['mining'], d['total'] = parse(alg, txt, wall)
    try: d['maxrss_kb'] = int(open(rf).read())
    except Exception: d['maxrss_kb'] = None
    d['metrics'] = metrics(txt)
    d['out_sha256'], d['out_count'] = canon(alg, wd, out)
    return d


FIELDS = ['dataset', 'support', 'alg', 'rep', 'status', 'mining_s', 'total_s', 'wall_s',
          'maxrss_kb', 'out_sha256', 'out_count', 'start_epoch']


def main():
    cfg = json.load(open(sys.argv[1])); root = sys.argv[2]
    only = sys.argv[3].split(',') if len(sys.argv) > 3 else None
    os.makedirs(root + '/runs', exist_ok=True)
    resf = root + '/results.csv'
    new = not os.path.exists(resf)
    w = open(resf, 'a', newline=''); cw = csv.writer(w)
    if new: cw.writerow(FIELDS + ['round_pos']); w.flush()
    host = socket.gethostname()

    def one(ds, sup, alg, r, pos):
        """Runs (or reloads) one repetition and returns its meta dict."""
        rd = f"{root}/runs/{ds}/{sup}/{alg}/r{r:+03d}"; mf = rd + '/meta.json'
        if os.path.exists(mf): return json.load(open(mf))
        d = run(alg, ds, sup, f'{SCRATCH}/{ds}_{sup}_{alg}', cfg['timeout'], cfg['memgb'])
        os.makedirs(rd, exist_ok=True)
        open(rd + '/stdout.log', 'w').write(d.pop('log'))
        d.update(dataset=ds, support=sup, alg=alg, rep=r, host=host, cpu=CPU, round_pos=pos)
        json.dump(d, open(mf + '.tmp', 'w'), indent=1); os.replace(mf + '.tmp', mf)
        cw.writerow([ds, sup, alg, r, d['status'], d.get('mining'), d.get('total'),
                     round(d['wall'], 6), d.get('maxrss_kb'), d.get('out_sha256'),
                     d.get('out_count'), round(d['start_epoch'], 3), pos]); w.flush()
        print(ds, sup, alg, r, d['status'], d.get('total'), flush=True)
        return d

    for ds, sups in cfg['grid'].items():
        if only and ds not in only: continue
        dead = {}
        for sup in sups:
            algs = [a for a in cfg['per_point_algs'].get(f'{ds}|{sup}', []) if a not in dead]
            nreps = {}
            for pos, alg in enumerate(algs):            # warm-up, discarded
                m = one(ds, sup, alg, -1, pos)
                if m['status'] != 'ok': dead[alg] = m['status']; continue
                nreps[alg] = cfg['reps_short'] if m['wall'] < cfg['long_threshold_s'] else cfg['reps']
            for r in range(cfg['reps_short']):          # measured rounds, rotated order
                live = [a for a in algs if a in nreps and a not in dead and r < nreps[a]]
                if not live: break
                k = r % len(live); order = live[k:] + live[:k]
                for pos, alg in enumerate(order):
                    m = one(ds, sup, alg, r, pos)
                    if m['status'] != 'ok': dead[alg] = m['status']


if __name__ == '__main__':
    main()
