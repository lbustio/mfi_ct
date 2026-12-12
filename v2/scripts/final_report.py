import csv,statistics as st,collections,sys
R=sys.argv[1]
rows=list(csv.DictReader(open(R+'/results.csv')))
T=collections.defaultdict(list);W=collections.defaultdict(list);RS=collections.defaultdict(list);ST={}
for r in rows:
    k=(r['dataset'],float(r['support']),r['alg'])
    if r['status']!='ok': ST.setdefault(k,r['status']); continue
    if r['rep'] in ('','-1') : continue
    T[k].append(float(r['total']));W[k].append(float(r['wall']));RS[k].append(float(r['maxrss_kb'] or 0))
comp=['fpmax','lcm','genmax','mafia','inla','fpmfia']
abl=['mfict3_nofhut','mfict3_nodense','mfict3_focus','mfict3_index','mfict_old']
med=lambda D,k: st.median(D[k]) if D.get(k) else None
order=['elpais','tdt','webdocs','kosarak','chess','connect']
out=[]
P=lambda *a: out.append(' '.join(str(x) for x in a))
P('## Versión nueva vs mejor rival (mediana de tiempo total; rwall = todos con tiempo de pared del proceso)\n')
P('| dataset | σ | nueva (s) | mejor rival | rival (s) | razón | razón pared | RSS nueva MB | rivales sin resultado |')
P('|---|---|---|---|---|---|---|---|---|')
wins=collections.Counter();n=collections.Counter();wwins=collections.Counter()
for ds in order:
  for s in sorted({k[1] for k in list(T)+list(ST) if k[0]==ds},reverse=True):
    v=med(T,(ds,s,'mfict3'));vw=med(W,(ds,s,'mfict3'))
    o={a:med(T,(ds,s,a)) for a in comp if med(T,(ds,s,a))};ow={a:med(W,(ds,s,a)) for a in comp if med(W,(ds,s,a))}
    if v is None: continue
    b=min(o,key=o.get) if o else None;bw=min(ow,key=ow.get) if ow else None
    r=v/o[b] if b else None; rw=vw/ow[bw] if bw else None
    n[ds]+=1; wins[ds]+= (r is None or r<1); wwins[ds]+=(rw is None or rw<1)
    fail={a:ST.get((ds,s,a),'skip') for a in comp if a not in o}
    P(f"| {ds} | {s} | {v:.3f} | {b} | {o[b]:.3f} | {r:.2f} | {rw:.2f} ({bw}) | {max(RS[(ds,s,'mfict3')])/1024:.0f} | {', '.join(f'{a}:{x}' for a,x in fail.items())} |" if b else f"| {ds} | {s} | {v:.3f} | ninguno | - | - | - | {max(RS[(ds,s,'mfict3')])/1024:.0f} | {fail} |")
P('\n## Umbrales ganados (tiempo interno / pared)\n')
for ds in order: P(f'- {ds}: {wins[ds]}/{n[ds]} ; pared {wwins[ds]}/{n[ds]}')
P('\n## Ablación (mediana total en s; razón respecto a la versión completa)\n')
P('| dataset | σ | completa | '+' | '.join(abl)+' |'); P('|---|---|---|'+'---|'*len(abl))
for ds in order:
  for s in sorted({k[1] for k in T if k[0]==ds and k[2] in abl},reverse=True):
    v=med(T,(ds,s,'mfict3'))
    P(f'| {ds} | {s} | {v:.3f} | '+' | '.join((f"{med(T,(ds,s,a)):.3f} ({med(T,(ds,s,a))/v:.2f}x)" if med(T,(ds,s,a)) else ST.get((ds,s,a),'-')) for a in abl)+' |')
print('\n'.join(out))
