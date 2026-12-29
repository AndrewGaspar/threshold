# Build an index of AlanWake2.exe: RTTI -> vtables, code->data LEA refs, call targets, functions.
import pefile,struct,pickle,sys,re,bisect
P=sys.argv[1]; pe=pefile.PE(P,fast_load=True); pe.parse_data_directories()
img=pe.get_memory_mapped_image(); base=pe.OPTIONAL_HEADER.ImageBase
sec={s.Name.rstrip(b'\0').decode():(s.VirtualAddress,s.Misc_VirtualSize) for s in pe.sections}
ex=pe.OPTIONAL_HEADER.DATA_DIRECTORY[3]
fn=[]; chain={}
for o in range(ex.VirtualAddress,ex.VirtualAddress+ex.Size,12):
    b,e,u=struct.unpack_from('<III',img,o)
    if not b: continue
    fl=img[u]>>3
    if fl&4:
        n=img[u+2]; n+=n&1; pb=struct.unpack_from('<I',img,u+4+2*n)[0]; chain[b]=pb
    fn.append((b,e))
fn.sort()
def root(b):
    while b in chain and chain[b]!=b: b=chain[b]
    return b
# RTTI
tds={}
dva,dsz=sec['.data']
for m in re.finditer(rb'\.\?A[VUW][^\0]{1,4000}\0',img[dva:dva+dsz]):
    tds[dva+m.start()-16]=m.group()[:-1].decode('latin1')
rva,rsz=sec['.rdata']; col={}
for o in range(rva,rva+rsz-24,4):
    s,off,cd,td,ch,self=struct.unpack_from('<6I',img,o)
    if s==1 and self==o and td in tds: col[o]=(tds[td],off)
vt={}
for o in range(rva,rva+rsz-8,8):
    q=struct.unpack_from('<Q',img,o)[0]-base
    if q in col: vt[o+8]=col[q]
# rip-relative refs + calls (linear regex scan)
tva,tsz=sec['.text']; t=img[tva:tva+tsz]
refs={}; calls={}
for m in re.finditer(rb'(?s)(?=[\x40-\x4f][\x8b\x8d\x89\x3b\x39\x63\x03][\x05\x0d\x15\x1d\x25\x2d\x35\x3d](....))',t):
    a=m.start(); d=struct.unpack('<i',m.group(1))[0]; refs.setdefault(tva+a+7+d,[]).append(tva+a)
for m in re.finditer(rb'(?s)(?=[\xe8\xe9](....))',t):
    a=m.start(); d=struct.unpack('<i',m.group(1))[0]; x=tva+a+5+d
    if tva<=x<tva+tsz: calls.setdefault(x,[]).append(tva+a)
st=set(b for b,e in fn)
calls={k:v for k,v in calls.items() if k in st or len(v)>1}
imps={}
for d in pe.DIRECTORY_ENTRY_IMPORT:
    for i in d.imports: imps[i.address-base]=(d.dll.decode(),(i.name or b'#%d'%(i.ordinal or 0)).decode())
pickle.dump(dict(img=bytes(img),base=base,sec=sec,fn=fn,chain=chain,vt=vt,refs=refs,calls=calls,imps=imps),open('idx.pkl','wb'))
print(len(fn),len(tds),len(col),len(vt),len(refs),len(calls),len(imps))
