# Query helpers over idx.pkl (made by idx.py EXE; path in $IDX). Needs pefile, capstone.
# e.g. python -i q.py; callers(0x2267230); sx("previouslineardepth"); raw([0x39271d4])
import pickle,struct,bisect,re,os
D=pickle.load(open(os.environ.get('IDX','idx.pkl'),'rb')); globals().update(D)
import capstone
md=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_64)
S=[b for b,e in fn]; END=dict(fn)
def root(b):
    while b in chain and chain[b]!=b: b=chain[b]
    return b
def func(a):
    i=bisect.bisect_right(S,a)-1
    return root(S[i]) if i>=0 and a<fn[i][1] else None
def frag(f): return [(b,e) for b,e in fn if root(b)==f]
def cstr(a,n=200):
    e=img.find(b'\0',a,a+n); s=img[a:e if e>0 else a+n]
    return s.decode('latin1') if len(s)>2 and all(32<=c<127 or c in(9,10) for c in s) else None
def xs(a): return sorted({func(r) for r in refs.get(a,[])}-{None})
def xsr(a): return [(r,func(r)) for r in refs.get(a,[])]
def callers(f): return sorted({func(c) for c in calls.get(f,[])}-{None})
def findstr(s):
    b=s.encode()+b'\0'; i=0; out=[]
    while (i:=img.find(b,i))>=0:
        if img[i-1]==0 or True: out.append(i)
        i+=1
    return out
def sx(s): return [(a,[(hex(r),hex(f or 0)) for r,f in xsr(a)]) for a in findstr(s) if xsr(a)]
def vtn(sub): return [(o,n) for o,n in vt.items() if sub in n[0]]
def slots(v,n=60):
    out=[]
    for i in range(n):
        q=struct.unpack_from('<Q',img,v+8*i)[0]-base
        if not(sec['.text'][0]<=q<sum(sec['.text'])) or (i and v+8*i in vt): break
        out.append(q)
    return out
def note(i):
    m=re.search(r'\[rip ([+-]) (0x[0-9a-f]+)\]',i.op_str); r=''
    if m:
        t=i.address+i.size+(int(m[2],16) if m[1]=='+' else -int(m[2],16))
        r=f'  ; {t:#x}'
        if t in vt: r+=' VT '+vt[t][0][:150]
        elif t in imps: r+=' IMP '+imps[t][1]
        else:
            s=cstr(t); r+=' "'+s[:90]+'"' if s else ''
    return r
def dis(f,full=True,lim=100000):
    for b,e in frag(f):
        for i in md.disasm(img[b:e],b):
            n=note(i)
            if full or n or i.mnemonic=='call': print(f'{i.address:#x} {i.mnemonic} {i.op_str}{n}')
            lim-=1
            if lim<=0: return
def raw(ts):
    """Every rip-relative access to the RVAs in ts, any encoding (VEX, FF 15): {rva: {function: [insn text]}}.
    q.py's xs() only knows REX mov/lea/cmp/add; use this before claiming 'the only place'."""
    ts=set(ts); lo,hi=min(ts),max(ts); va,sz=sec['.text']; t=img[va:va+sz]; out={x:{} for x in ts}
    up=struct.unpack_from
    for q in range(2,sz-4):
        x=va+q+4+up('<i',t,q)[0]
        if not lo-4<=x<=hi: continue
        for imm in (0,1,4):
            if x+imm in ts:
                f=func(va+q)
                if f is None: continue
                b,e=fn[bisect.bisect_right(S,va+q)-1]
                for i in md.disasm(img[b:e],b):
                    if i.address<=va+q<i.address+i.size:
                        if i.address+i.size==va+q+4+imm: out[x+imm].setdefault(f,[]).append(f'{i.address:#x} {i.mnemonic} {i.op_str}')
                        break
    return out
