import json,glob,statistics as st,collections,sys
T=collections.defaultdict(list);W=collections.defaultdict(list);ST={};H=collections.defaultdict(set);CPU=set()
for f in glob.glob('/home/user/h2h/runs/*/*/*/r*/meta.json'):
    d=json.load(open(f)); k=(d['dataset'],float(d['support']),d['alg']); CPU.add(d.get('cpu'))
    if d['status']!='ok' or d.get('total') is None: ST.setdefault(k,d['status'] if d['status']!='ok' else 'incomplete'); continue
    if d['rep']<0: continue
    T[k].append(d['total']);W[k].append(d['wall']);H[k[:2]].add(d['out_sha256'])
med=lambda D,k: st.median(D[k]) if D.get(k) else None
print('CPU:',CPU)
print('| dataset | σ | modo 8 (s) | rival 1 | (s) | rival 2 | (s) | razón vs mejor | razón pared | hashes |'); print('|---|---|---|---|---|---|---|---|---|---|')
W1=collections.Counter();N=collections.Counter();WW=collections.Counter()
order=[x for x in ['elpais','tdt','webdocs','kosarak','chess','connect'] if len(sys.argv)==1 or x in sys.argv[1:]]
for ds in order:
  for s in sorted({k[1] for k in T if k[0]==ds},reverse=True):
    v=med(T,(ds,s,'mfict8')); vw=med(W,(ds,s,'mfict8'))
    rv=sorted({k[2] for k in list(T)+list(ST) if k[:2]==(ds,s) and k[2]!='mfict8'})
    o={a:med(T,(ds,s,a)) for a in rv if med(T,(ds,s,a))}; ow={a:med(W,(ds,s,a)) for a in rv if med(W,(ds,s,a))}
    b=min(o,key=o.get) if o else None; bw=min(ow,key=ow.get) if ow else None
    r=v/o[b] if b else None; rw=vw/ow[bw] if bw else None
    N[ds]+=1; W1[ds]+=(r is None or r<1); WW[ds]+=(rw is None or rw<1)
    cells=' | '.join(f"{a} | {o[a]:.3f}" if a in o else f"{a} | {ST.get((ds,s,a),'-')}" for a in rv)
    print(f"| {ds} | {s} | {v:.3f} | {cells} | {r if r else float('nan'):.2f} | {rw if rw else float('nan'):.2f} | {len(H[(ds,s)])} |")
print()
for ds in order: print(f'- {ds}: gana {W1[ds]}/{N[ds]} (pared {WW[ds]}/{N[ds]})')
