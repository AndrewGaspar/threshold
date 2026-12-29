#!/usr/bin/env python3
"""Cheap static index of a monolithic x64 PE (no Ghidra): RTTI -> vtables, RIP-relative and call
xrefs by byte pattern, function bounds from .pdata. Heuristic: a pattern hit inside another
instruction is possible, so confirm with `dis`. Needs pefile, numpy, capstone.

  exeidx.py EXE rtti REGEX      type name -> vtable RVA(s), the slots, functions that take its address
  exeidx.py EXE str REGEX       string -> functions that reference it
  exeidx.py EXE xref RVA...     functions that reference / call an RVA
  exeidx.py EXE callees RVA     direct calls, named imports and strings used by the function at RVA
  exeidx.py EXE dis RVA [N]     disassemble (N instructions; default the whole function)
"""
import sys, re, struct, bisect, os, pickle, hashlib
import numpy as np, pefile

class Exe:
    def __init__(s, path):
        s.pe = pefile.PE(path, fast_load=True); s.pe.parse_data_directories([1, 13])
        s.base = s.pe.OPTIONAL_HEADER.ImageBase
        s.img = bytes(s.pe.get_memory_mapped_image())
        sec = {x.Name.rstrip(b'\0').decode(): (x.VirtualAddress, x.VirtualAddress + min(x.Misc_VirtualSize, x.SizeOfRawData)) for x in s.pe.sections}
        s.sec = sec; s.text = sec['.text']; s.rdata = sec['.rdata']; s.data = sec['.data']
        s.imp = {i.address - s.base: d.dll.decode() + '!' + (i.name or b'?').decode()
                 for d in getattr(s.pe, 'DIRECTORY_ENTRY_IMPORT', []) for i in d.imports}
        a, b = sec['.pdata']; n = (b - a) // 12
        pd = np.frombuffer(s.img, '<u4', n * 3, a).reshape(n, 3); pd = pd[pd[:, 0] != 0]
        s.frag = {}
        begins = []
        for x, y, u in pd.tolist():
            root = x; uu = u; k = 0
            while uu < len(s.img) and (s.img[uu] >> 3) & 4 and k < 16:  # UNW_FLAG_CHAININFO
                c = s.img[uu + 2]; p = uu + 4 + 2 * ((c + 1) & ~1)
                root, _, uu = struct.unpack_from('<III', s.img, p); k += 1
            begins.append((x, y, root))
        begins.sort(); s.fn = begins; s.fb = [f[0] for f in begins]
        ck = os.path.join(os.environ.get('EXEIDX_CACHE', '/tmp'), 'exeidx-%s.npz' % hashlib.sha1(s.img[:4096] + struct.pack('<Q', len(s.img))).hexdigest()[:12])
        if os.path.exists(ck):
            z = np.load(ck); s.xt, s.xs, s.ct, s.cs = (z[k] for k in ('xt', 'xs', 'ct', 'cs'))
        else:
            t0, t1 = s.text; buf = np.frombuffer(s.img, 'u1', t1 - t0, t0)
            n = len(buf) - 8; pos = np.arange(2, n, dtype=np.int64)
            d = (buf[pos].astype(np.uint32) | buf[pos + 1].astype(np.uint32) << 8 | buf[pos + 2].astype(np.uint32) << 16 | buf[pos + 3].astype(np.uint32) << 24).astype(np.int32).astype(np.int64)
            modrm = buf[pos - 1]; tgt = pos + t0 + 4 + d
            m = ((modrm & 0xC7) == 5) & (tgt >= t0) & (tgt < len(s.img))
            xs = []; xt = []
            for extra in (0, 1, 4):  # trailing immediate size
                q = m if extra == 0 else m & (np.isin(buf[pos - 2], (0x80, 0x83, 0xC6, 0xC1, 0x6B)) if extra == 1 else np.isin(buf[pos - 2], (0x81, 0xC7, 0x69)))
                xs.append(pos[q] + t0); xt.append(tgt[q] + extra)
            xs = np.concatenate(xs); xt = np.concatenate(xt); o = np.argsort(xt, kind='stable'); s.xt, s.xs = xt[o], xs[o]
            m = np.isin(modrm, (0xE8, 0xE9)) & (tgt >= t0) & (tgt < t1)
            cs = pos[m] + t0; ct = tgt[m]; o = np.argsort(ct, kind='stable'); s.ct, s.cs = ct[o], cs[o]
            np.savez(ck, xt=s.xt, xs=s.xs, ct=s.ct, cs=s.cs)
    def func(s, rva):
        i = bisect.bisect_right(s.fb, rva) - 1
        if i >= 0 and s.fn[i][0] <= rva < s.fn[i][1]: return s.fn[i][2]
        return None
    def frags(s, root): return [(a, b) for a, b, r in s.fn if r == root]
    def refs(s, rva, calls=True):
        out = [('ref', int(x)) for x in s.xs[np.searchsorted(s.xt, rva):np.searchsorted(s.xt, rva, 'right')]]
        if calls: out += [('call', int(x)) for x in s.cs[np.searchsorted(s.ct, rva):np.searchsorted(s.ct, rva, 'right')]]
        return out
    def u64refs(s, rva):  # pointers to rva in .rdata/.data
        pat = struct.pack('<Q', s.base + rva); r = []
        for a, b in (s.rdata, s.data):
            i = s.img.find(pat, a, b)
            while i >= 0:
                r.append(i); i = s.img.find(pat, i + 1, b)
        return r
    def vtables(s, name_rva):  # name_rva = RVA of the decorated name (.?AV...)
        td = name_rva - 16; pat = struct.pack('<I', td); a, b = s.rdata; i = s.img.find(pat, a, b); r = []
        while i >= 0:
            col = i - 12
            if struct.unpack_from('<I', s.img, col)[0] == 1 and struct.unpack_from('<I', s.img, col + 20)[0] == col:
                r += [(x + 8, struct.unpack_from('<I', s.img, col + 4)[0]) for x in s.u64refs(col)]
            i = s.img.find(pat, i + 1, b)
        return r
    def slots(s, vt, n=64):
        r = []
        for k in range(n):
            p = struct.unpack_from('<Q', s.img, vt + 8 * k)[0] - s.base
            if not (s.text[0] <= p < s.text[1]): break
            r.append(p)
        return r
    def cstr(s, rva):
        e = s.img.find(b'\0', rva, rva + 400)
        t = s.img[rva:e]
        return t.decode('latin1') if e > rva + 3 and all(32 <= c < 127 or c in (10, 9) for c in t) else None
    def where(s, rva):
        f = s.func(rva); return '%#x(+%#x)' % (f, rva - f) if f is not None else '?%#x' % rva

def main():
    e = Exe(sys.argv[1]); cmd = sys.argv[2]; a = sys.argv[3:]
    if cmd == 'rtti':
        for m in re.finditer(rb'\.\?A[VU][^\0]{2,4000}', e.img[e.data[0]:e.data[1]]):
            nm = m.group().decode('latin1')
            if re.search(a[0], nm):
                for vt, off in e.vtables(e.data[0] + m.start()):
                    print(nm[:230], '\n   vt', hex(vt), 'off', hex(off), 'slots', [hex(x) for x in e.slots(vt, int(a[1]) if len(a) > 1 else 8)], 'users', sorted({e.where(x) for _, x in e.refs(vt)})[:8])
    elif cmd == 'str':
        for sec in (e.rdata, e.data):
            for m in re.finditer(rb'[\x20-\x7e]{4,}', e.img[sec[0]:sec[1]]):
                t = m.group().decode()
                if re.search(a[0], t):
                    print(hex(sec[0] + m.start()), t[:160], sorted({e.where(x) for _, x in e.refs(sec[0] + m.start())})[:10])
    elif cmd == 'xref':
        for r in a:
            r = int(r, 16); print(hex(r), e.imp.get(r, ''), [k + ' ' + e.where(x) for k, x in e.refs(r)][:60], 'ptrs', [hex(x) for x in e.u64refs(r)][:20])
    elif cmd in ('dis', 'callees'):
        import capstone
        md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64); r = int(a[0], 16)
        fr = e.frags(r) or [(r, r + 0x400)]; lim = int(a[1]) if len(a) > 1 else 10**9; n = 0
        for x, y in fr:
            for i in md.disasm(e.img[x:y], x):
                note = ''
                m = re.search(r'\[rip ([+-]) (0x[0-9a-f]+|\d+)\]', i.op_str)
                if m:
                    t = i.address + i.size + int(m.group(2), 0) * (1 if m.group(1) == '+' else -1)
                    note = '; %#x %s' % (t, e.imp.get(t) or (repr(e.cstr(t)) if e.rdata[0] <= t < e.data[1] and e.cstr(t) else ''))
                elif i.mnemonic in ('call',) and i.op_str.startswith('0x'): note = ';'
                if cmd == 'dis': print(hex(i.address), i.mnemonic, i.op_str, note)
                elif i.mnemonic == 'call' or "'" in note or '!' in note: print(hex(i.address), i.mnemonic, i.op_str if not m else '', note[:200])
                n += 1
                if n >= lim: return
main()
