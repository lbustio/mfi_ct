import csv,json,glob,statistics as st,collections,sys
# competitors from campaign 2 results.csv (already validated by aggregate.py); mfict8* from campaign 3 meta.json copies
T=collections.defaultdict(list);W=collections.defaultdict(list);ST={};H=collections.defaultdict(set)
for r in csv.DictReader(open('/tmp/agg/results.csv')):
    k=(r['dataset'],float(r['support']),r['alg'])
    if r['status']!='ok': ST.setdefault(k,r['status']); continue
    if r['rep'] in ('','-1'): continue
    T[k].append(float(r['total']));W[k].append(float(r['wall'])); H[k[:2]].add(r['out_sha256'])
for f in glob.glob('/home/user/c3all/runs/*/*/*/r*/meta.json'):
    d=json.load(open(f)); k=(d['dataset'],float(d['support']),d['alg'])
    if d['status']!='ok' or d.get('total') is None: ST.setdefault(k,d['status']); continue
    if d['rep']<0: continue
    T[k].append(d['total']);W[k].append(d['wall']); H[k[:2]].add(d['out_sha256'])
comp=['fpmax','lcm','genmax','mafia','inla','fpmfia']
med=lambda D,k: st.median(D[k]) if D.get(k) else None
order=[x for x in ['elpais','tdt','webdocs','kosarak','chess','connect'] if x in sys.argv[1:] or len(sys.argv)==1]
print('| dataset | σ | modo 8 (s) | campaña 2 (s) | mejor rival | rival (s) | razón | razón pared | hashes |'); print('|---|---|---|---|---|---|---|---|---|')
wins=collections.Counter();n=collections.Counter();ww=collections.Counter()
for ds in order:
  for s in sorted({k[1] for k in T if k[0]==ds and k[2]=='mfict8'},reverse=True):
    v=med(T,(ds,s,'mfict8'));vw=med(W,(ds,s,'mfict8')); v3=med(T,(ds,s,'mfict3'))
    o={a:med(T,(ds,s,a)) for a in comp if med(T,(ds,s,a))};ow={a:med(W,(ds,s,a)) for a in comp if med(W,(ds,s,a))}
    b=min(o,key=o.get) if o else None;bw=min(ow,key=ow.get) if ow else None
    r=v/o[b] if b else None; rw=vw/ow[bw] if bw else None
    n[ds]+=1; wins[ds]+=(r is None or r<1); ww[ds]+=(rw is None or rw<1)
    print(f"| {ds} | {s} | {v:.3f} | {v3:.3f} | {b or '-'} | {o[b] if b else float('nan'):.3f} | {r if r else float('nan'):.2f} | {rw if rw else float('nan'):.2f} | {len(H[(ds,s)])} |")
print()
for ds in order: print(f'- {ds}: gana {wins[ds]}/{n[ds]} (pared {ww[ds]}/{n[ds]})')
abl=['mfict8_nofhut','mfict8_nodense','mfict8_focus','mfict8_hyb6','mfict3_index','mfict_old']
print('\n| dataset | σ | modo 8 | '+' | '.join(abl)+' |'); print('|---|---|---|'+'---|'*len(abl))
for ds in order:
  for s in sorted({k[1] for k in T if k[0]==ds and k[2]=='mfict8_focus'},reverse=True):
    v=med(T,(ds,s,'mfict8'))
    print(f'| {ds} | {s} | {v:.3f} | '+' | '.join((f"{med(T,(ds,s,a))/v:.2f}x" if med(T,(ds,s,a)) else ST.get((ds,s,a),'-')) for a in abl)+' |')
