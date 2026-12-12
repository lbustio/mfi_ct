import csv,json,glob,statistics as st,collections,re,random
H2=collections.defaultdict(set)
for r in csv.DictReader(open('/tmp/agg/results.csv')):
    if r['status']=='ok' and r['out_sha256']: H2[(r['dataset'],float(r['support']))].add(r['out_sha256'])
def load(root):
    R=[]
    for f in glob.glob(root+'/runs/*/*/*/r*/meta.json'):
        d=json.load(open(f)); d['_f']=f; R.append(d)
    return R
A=load('/home/user/h2hall'); C=load('/home/user/c3all')
print('h2h runs',len(A),'measured',sum(1 for d in A if d['rep']>=0),'| c3 runs',len(C),'measured',sum(1 for d in C if d['rep']>=0))
print('status h2h',collections.Counter(d['status'] for d in A),'c3',collections.Counter(d['status'] for d in C))
# hash agreement
bad=0;cfg=set()
for d in A+C:
    if d['status']=='ok' and d.get('total') is not None:
        k=(d['dataset'],float(d['support'])); cfg.add(k)
        if H2[k] and d['out_sha256'] not in H2[k]: bad+=1
print('configs',len(cfg),'hash disagreements with campaign2:',bad, 'c2 multi-hash configs',sum(1 for k in cfg if len(H2[k])>1))
T=collections.defaultdict(list);RS=collections.defaultdict(list);CNT={}
for d in A:
    if d['status']!='ok' or d.get('total') is None or d['rep']<0: continue
    k=(d['dataset'],float(d['support']),d['alg']); T[k].append(d['wall']); RS[k].append(d['maxrss_kb']/1024); CNT[k[:2]]=d['out_count']
def ci(v,B=2000):
    random.seed(1); m=sorted(st.median(random.choices(v,k=len(v))) for _ in range(B)); return m[int(.025*B)],m[int(.975*B)-1]
hw=[]
for k,v in T.items():
    if len(v)>=3: lo,hi=ci(v); hw.append((hi-lo)/2/st.median(v))
hw.sort(); print('CI rel half width median %.3f p90 %.3f max %.3f n=%d'%(st.median(hw),hw[int(.9*len(hw))],hw[-1],len(hw)))
nm={'fpmax':'FPmax*','mafia':'MAFIA','inla':'INLA-MFP','genmax':'GenMax','fpmfia':'FP-MFIA','lcm':'LCM'}
best=collections.Counter(); sec=collections.Counter()
for ds in ['elpais','tdt','webdocs','kosarak','chess','connect']:
    print('==',ds)
    for s in sorted({k[1] for k in T if k[0]==ds},reverse=True):
        v=st.median(T[(ds,s,'mfict8')]); o=sorted((st.median(T[k]),k[2]) for k in T if k[:2]==(ds,s) and k[2]!='mfict8')
        lo,hi=ci(T[(ds,s,'mfict8')])
        txt=' '.join(f"{nm[a]}={t:.3f}(rss {max(RS[(ds,s,a)]):.0f})" for t,a in o)
        if o: best[(ds,o[0][1])]+=1
        dis=''
        if o:
            l2,h2=ci(T[(ds,s,o[0][1])]); dis='disjoint' if hi<l2 or h2<lo else 'OVERLAP'
        print(f"{s} n={CNT[(ds,s)]} mfict={v:.3f}[{lo:.3f},{hi:.3f}] rss={max(RS[(ds,s,'mfict8')]):.0f} | {txt} | ratio={v/o[0][0] if o else float('nan'):.2f} {dis}")
print(best)
