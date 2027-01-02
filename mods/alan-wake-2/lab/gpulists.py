"""gpulists.py q.json: GPU time per submitted list and update, from vkd3d-proton's own queue profile (env.VKD3D_QUEUE_PROFILE=C:/windows/temp/q.json in the
instance; about 1 MB a second; take `tail -c 24000000`). An update runs from one start of the async compute list to the next. See LAB.md, 2027-01-02."""
import sys,re,json,collections,statistics as st
ev=[]
for l in open(sys.argv[1],errors='replace'):
    try: d=json.loads(l.strip().rstrip(','))
    except: continue
    if d.get('ph')=='X' and str(d.get('tid','')).startswith('family') and (d['name'].startswith('SUBMIT') or d['name'].startswith('PRESENT')): ev.append(d)
sub=[e for e in ev if e['name'][0]=='S']; sub.sort(key=lambda e:e['ts'])
comp=[e for e in sub if 'COMPUTE' in e['tid']]; d=[e for e in sub if 'COMPUTE' not in e['tid']]
# an update = between starts of compute submits
fr=[];
for a,b in zip(comp[5:-5],comp[6:-4]):
    fr.append((a['ts'],b['ts'],a['dur']))
import bisect
ts=[e['ts'] for e in d]; sig=collections.Counter(); rows=collections.defaultdict(list)
for a,b,c in fr:
    i,j=bisect.bisect(ts,a),bisect.bisect(ts,b); x=[(e['dur']/1000) for e in d[i:j]]; big=[v for v in x if v>.3]
    sig[len(big)]+=1; rows[len(big)].append((b-a,c,sum(x),x,big))
print(sys.argv[1],'updates',len(fr),'period',round(st.median(b-a for a,b,c in fr)/1000,2),'compute',round(st.median(c for a,b,c in fr)/1000,2),'direct busy',round(st.median(r[2] for v in rows.values() for r in v),2),sig.most_common(4))
for n,_ in sig.most_common(2):
    print('  ',n,'big lists, medians:',[round(st.median(r[4][k] for r in rows[n]),2) for k in range(n)],'small',round(st.median(sum(v for v in r[3] if v<=.3) for r in rows[n]),2))
