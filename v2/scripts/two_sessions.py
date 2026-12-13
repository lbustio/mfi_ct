#!/usr/bin/env python3
"""Verdicts of the comparison over the two interleaved sessions.

Usage: python3 v2/scripts/two_sessions.py [RESULTS_DIR]
A configuration counts as faster (F) or slower (S) only when the 95% bootstrap
intervals of the medians are disjoint, in the same direction, in both sessions;
otherwise it is unresolved (U). Also prints the drift between sessions, peak
memory, and the split of wall time into mining and the rest."""
import csv,random,statistics as st,collections,sys,os
ROOT=sys.argv[1] if len(sys.argv)>1 else os.path.join(os.path.dirname(os.path.abspath(__file__)),'..','results'); ORDER=['elpais','tdt','webdocs','kosarak','chess','connect']
NM={'fpmax':'FPmax*','mafia':'MAFIA','inla':'INLA-MFP','genmax':'GenMax','fpmfia':'FP-MFIA','lcm':'LCM'}
def load(p):
    T=collections.defaultdict(list);M=collections.defaultdict(list);RS=collections.defaultdict(list);n=0;H=collections.defaultdict(set)
    for r in csv.DictReader(open(p)):
        n+=1
        if r['status']!='ok': print('NONOK',r['dataset'],r['support'],r['alg'],r['rep'],r['status']); continue
        k=(r['dataset'],float(r['support']),r['alg']); H[k[:2]].add(r['out_sha256'])
        if r['rep']=='-1': continue
        T[k].append(float(r['wall_s']))
        if r['mining_s'] not in('','None'): M[k].append(float(r['mining_s']))
        RS[k].append(float(r['maxrss_kb'])/1024)
    return T,M,RS,n,H
def ci(v,B=2000):
    rnd=random.Random(1);m=sorted(st.median(rnd.choices(v,k=len(v))) for _ in range(B));return m[int(.025*B)],m[int(.975*B)-1]
S={s:load(f'{ROOT}/{s}/results.csv') for s in('sessionA','sessionB')}
print('rows',{s:S[s][3] for s in S})
hw=[]
for s in S:
    for k,v in S[s][0].items():
        if len(v)>=3: lo,hi=ci(v); hw.append((hi-lo)/2/st.median(v))
hw.sort(); print('CI half-width: median %.3f p90 %.3f max %.3f'%(st.median(hw),hw[int(.9*len(hw))],hw[-1]))
# hashes equal across sessions
HA,HB=S['sessionA'][4],S['sessionB'][4]; print('hash mismatch A/B:',sum(1 for k in HA if k in HB and HA[k]!=HB[k]),'multi:',sum(1 for k in HA if len(HA[k])>1)+sum(1 for k in HB if len(HB[k])>1))
def verd(T,ds,s):
    comp=sorted((st.median(T[k]),k[2]) for k in T if k[:2]==(ds,s) and k[2]!='mfict')
    if not comp: return None
    a=T[(ds,s,'mfict')]; la,ha=ci(a); lb,hb=ci(T[(ds,s,comp[0][1])])
    return ('F' if ha<lb else 'S' if hb<la else 'U'), st.median(a)/comp[0][0], comp
tot=collections.Counter(); drift=collections.defaultdict(list)
for ds in ORDER:
    c=collections.Counter(); rat=[]; best=[]; lines=[]
    TA,TB=S['sessionA'][0],S['sessionB'][0]
    for s in sorted({k[1] for k in TA if k[0]==ds},reverse=True):
        va=verd(TA,ds,s); vb=verd(TB,ds,s) if (ds,s,'mfict') in TB else None
        ma=st.median(TA[(ds,s,'mfict')]); mb=st.median(TB[(ds,s,'mfict')]) if (ds,s,'mfict') in TB else float('nan')
        drift[ds].append(mb/ma)
        for k in TA:
            if k[:2]==(ds,s) and k[2]!='mfict' and k in TB: drift['comp'].append(st.median(TB[k])/st.median(TA[k]))
        if va is None: lines.append(f'  {s}: mfict A={ma:.3f} B={mb:.3f} no competitor'); continue
        both='?' if vb is None else (va[0] if va[0]==vb[0] else 'U')
        c[both]+=1; tot[both]+=1; rat+= [va[1]]+([vb[1]] if vb else []); best.append(va[2][0][1]); 
        if vb: best.append(vb[2][0][1])
        lines.append(f"  {s}: A mfict={ma:.3f} {' '.join(f'{NM[a]}={t:.3f}' for t,a in va[2])} r={va[1]:.2f}{va[0]} | B mfict={mb:.3f} "+(f"{' '.join(f'{NM[a]}={t:.3f}' for t,a in vb[2])} r={vb[1]:.2f}{vb[0]}" if vb else '')+f' => {both}')
    print(ds,'ratio %.2f-%.2f'%(min(rat),max(rat)) if rat else '',dict(c),sorted(set(NM[b] for b in best))); print('\n'.join(lines))
print('TOTAL',dict(tot))
al=[abs(x-1) for d in ORDER for x in drift[d] if x==x]; al.sort(); print('mfict drift |B/A-1| median %.3f p90 %.3f max %.3f'%(st.median(al),al[int(.9*len(al))],al[-1]))
cl=sorted(abs(x-1) for x in drift['comp']); print('competitor drift median %.3f p90 %.3f max %.3f'%(st.median(cl),cl[int(.9*len(cl))],cl[-1]))
# figure data from pooled? use session A
