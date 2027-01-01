"""Which guest registers have to reach the register file (Ctx) at a call, a tail jump and a return.

The translator keeps the guest registers in host locals and writes them to the Ctx around every call. Most of what it wrote was
dead: the scratch registers x9-x17 / v16-v31 and the flags do not survive a call in compiled ARM code, arguments only matter if the
callee reads them, and after a return only x0, x1, v0-v3 and the callee-saved registers count. Leaving the dead ones out also lets the
compiler drop the code that computed them (above all the four flags of every compare).

Nothing is taken for granted about the game's own functions: a forward pass over every function finds what it reads
before writing, and what it reads after a call without writing it first (hand-written assembly, outlined code). Over the whole game:
  C[f]  registers f certainly reads from its caller (an instruction reads them; direct calls followed)
  M[f]  the same plus what f may hand on to code we do not see (argument registers at indirect calls and imports; everything for
        functions with a runtime hook)
  U[f]  registers f reads after one of its calls: they stay stored at f's calls, and every direct callee of f must return them
  O[f]  registers f has to leave in the Ctx when it returns (from the U and O of its direct callers)
  B[f]  callee-saved registers f does not bring back unchanged (fragments, outlined epilogues, assembly): its callers load them again;
        after every other call x19-x29 / v8-v15 simply stay in the caller's locals
Masks: bits 0-30 x0-x30, bit 31 the flags, bits 32-63 v0-v31. Only the registers in K are ever left out."""
import os, re, functools

FL = 1 << 31
def _x(a, b): return sum(1 << n for n in range(a, b + 1))
def _v(a, b): return sum(1 << (32 + n) for n in range(a, b + 1))
K = _x(2, 17) | FL | _v(4, 7) | _v(16, 31)
ARGS = (_x(2, 8) | _v(4, 7)) & K                 # what an unseen callee may read (x0, x1, v0-v3 are always stored)
ALL = K
KEEP = os.environ.get('WZM_LIVE_KEEP', '1') != '0'       # 0: load the callee-saved registers again after every call
SCRATCH = _x(9, 17) | FL | _v(16, 31)
CS = _x(19, 29) | _v(8, 15)                        # callee-saved (of v8-v15 the lower half, which is all a caller may count on)
NORETURN = {'__stack_chk_fail', 'abort', 'exit', '_exit', '__cxa_throw', '__cxa_rethrow', '_Unwind_Resume', '__assert2', '__assert_fail',
            'longjmp', '_longjmp', 'siglongjmp', 'pthread_exit', '__cxa_pure_virtual', '_ZSt9terminatev', '__cxa_bad_cast', '__fortify_fail'}

_R = re.compile(r'\b([xwbhsdqv])(\d{1,2})\b')
_RANGE = re.compile(r'v(\d+)\.\w+ - v(\d+)')
def mentioned(ops):
    m = 0
    for r in _R.finditer(ops):
        n = int(r.group(2))
        if r.group(1) in 'xw':
            if n <= 30: m |= 1 << n
        elif n < 32: m |= 1 << (32 + n)
    r = _RANGE.search(ops)
    if r:
        i, e = int(r.group(1)), int(r.group(2))
        while i != e: m |= 1 << (32 + i); i = (i + 1) % 32
    return m

# instructions whose first operand is written in full and not read (anything not listed counts as reading all it mentions)
_D1 = set('''mov movz movn mvn adr adrp add adds sub subs and ands orr orn eor eon bic bics neg negs lsl lsr asr ror lslv lsrv asrv rorv
madd msub mul mneg smull umull smaddl umaddl smsubl umsubl smulh umulh smnegl umnegl sdiv udiv extr ubfx sbfx ubfiz sbfiz ubfm sbfm sxtb sxth sxtw uxtb uxth uxtw
rbit rev rev16 rev32 rev64 clz cls cset csetm csel csinc csinv csneg cinc cinv cneg adc adcs sbc sbcs ngc ngcs
ldr ldrb ldrh ldrsb ldrsh ldrsw ldur ldurb ldurh ldursb ldursh ldursw ldar ldarb ldarh ldapr ldaprb ldaprh ldxr ldxrb ldxrh ldaxr ldaxrb ldaxrh ldtr ldtrb ldtrh mrs umov smov
fmov fadd fsub fmul fdiv fnmul fmadd fmsub fnmadd fnmsub fsqrt fneg fabs fabd fmin fmax fminnm fmaxnm fmulx fcsel fcvt fcvtzs fcvtzu fcvtas fcvtau fcvtms fcvtmu
fcvtns fcvtnu fcvtps fcvtpu scvtf ucvtf frinta frinti frintm frintn frintp frintx frintz fcvtl fcvtl2 fcvtn frecpe frecps frsqrte frsqrts
movi mvni dup shl sshr ushr sshl ushl sshll ushll sshll2 ushll2 sxtl uxtl sxtl2 uxtl2 xtn shrn zip1 zip2 uzp1 uzp2 trn1 trn2 ext tbl
cmeq cmgt cmge cmhi cmhs cmle cmlt cmtst fcmeq fcmgt fcmge fcmle fcmlt facgt facge faddp fmaxp fminp fmaxnmp fminnmp fmaxv fminv fmaxnmv fminnmv
addp addv saddlp uaddlp saddlv uaddlv smaxv umaxv sminv uminv smax umax smin umin smaxp umaxp sminp uminp smull2 umull2 saddl uaddl saddl2 uaddl2 ssubl usubl ssubl2 usubl2
saddw uaddw saddw2 uaddw2 uhadd shadd urhadd srhadd uabd sabd uabdl sabdl abs not cnt sqxtn uqxtn sqxtun uqadd sqadd uqsub sqsub sqdmulh sqrdmulh'''.split())
_D2 = {'ldp', 'ldnp', 'ldpsw', 'ldxp', 'ldaxp'}
_READS_DEST_2OP = {'orr', 'bic'}                 # vector immediate forms (two operands) change their destination
_F_USE = set('''csel csinc csinv csneg cset csetm cinc cinv cneg ccmp ccmn fcsel fccmp fccmpe adc adcs sbc sbcs ngc ngcs rmif setf8 setf16 cfinv axflag xaflag'''.split())
_STX = {'stxr', 'stxrb', 'stxrh', 'stlxr', 'stlxrb', 'stlxrh', 'stxp', 'stlxp'}
_LSE = re.compile(r'^(?:ldadd|ldclr|ldeor|ldset|ldsmax|ldsmin|ldumax|ldumin|swp)(?:a|l|al)?[bh]?$')
_F_DEF = {'cmp', 'cmn', 'tst', 'adds', 'subs', 'ands', 'bics', 'negs', 'fcmp', 'fcmpe'}

def _split(s):
    out, depth, cur = [], 0, ''
    for ch in s:
        if ch in '[{': depth += 1
        elif ch in ']}': depth -= 1
        if ch == ',' and depth == 0: out.append(cur.strip()); cur = ''
        else: cur += ch
    if cur.strip(): out.append(cur.strip())
    return out

@functools.lru_cache(maxsize=400000)
def use_def(mn, ops):
    """(registers read, registers written in full) by one instruction that is not a call or jump; in doubt: read"""
    u = d = 0
    if mn == 'mrs': u |= FL if 'nzcv' in ops.lower() else 0
    elif mn in _F_USE or mn.startswith('b.') or mn.startswith('bc.'): u |= FL
    elif mn in _F_DEF or mn == 'msr' and 'nzcv' in ops.lower(): d |= FL
    if mn in _STX or _LSE.match(mn):                 # the status register / the old value is written, everything else is read
        o = _split(ops); k = 0 if mn in _STX else 1; w = mentioned(o[k]); r = mentioned(','.join(o[:k] + o[k + 1:]))
        return (u | r) & K, (d | w & ~r) & K
    n = 1 if mn in _D1 else 2 if mn in _D2 else 0
    if n:
        o = _split(ops)
        if len(o) > n - 1 + (1 if n == 1 else 0) and all(re.match(r'^(?:[xwbhsdq]\d{1,2}|v\d{1,2}\.\d*[bhsdq]|[xw]zr|w?sp)$', t) for t in o[:n]) and \
           not (mn in _READS_DEST_2OP and len(o) == 2 or mn in _READS_DEST_2OP and o[0][0] == 'v' and any(t.startswith('#') for t in o[1:2])):
            for t in o[:n]: d |= mentioned(t)
            return (u | mentioned(','.join(o[n:]))) & K, d & K
    return (u | mentioned(ops)) & K, d & K

_CB = ('cbz', 'cbnz', 'tbz', 'tbnz')
def _label(ops):
    t = ops.rsplit(',', 1)[-1].strip(); i = t.find('<')
    if i >= 0: t = t[:i].strip()
    return int(t.lstrip('#'), 16)

def br_kind(insns, ix, i):
    """'p': br through a pointer (a tail call), 't': computed address (a jump table) or unclear"""
    reg = insns[i][2].split(',')[0].strip(); n = reg[1:]
    pat = re.compile(r'^[xw]%s$' % n)
    for k in range(i - 1, max(-1, i - 40), -1):
        a, mn, ops = insns[k]; o = _split(ops)
        if mn in _D2 and any(pat.match(t) for t in o[:2]): return 'p'
        if not o or not pat.match(o[0]) or mn[:2] in ('st', 'cb', 'tb', 'cm'): continue
        return 'p' if mn in ('ldr', 'ldur', 'ldar', 'ldapr', 'mov') else 't'
    return 'p' if int(n) <= 8 else 't'                # still the caller's argument

def scan(tr, entries, start, end, insns, jt):
    """one forward pass from `entries`. Returns (certain reads, maybe reads, reads after a call, {callee: (P, P maybe, after a call)},
    after-a-call mask at returns, tail callees)"""
    n = len(insns); ix = {a: i for i, (a, _, _) in enumerate(insns)}
    A1 = ALL; init = ALL | ALL << 64; L = {}; work = set()
    for e in entries:
        if e in ix: L[ix[e]] = init; work.add(ix[e])
    gc = gm = du = dret = 0; calls = {}; tails = set(); mask = (1 << 64) - 1
    def call(t, st, tail):
        nonlocal gm
        if t in tr.plt: gm |= (st >> 64) & ARGS; return
        c = calls.get(t, 0); calls[t] = c | st
        if tail: tails.add(t)
    while work:
        i = min(work); work.discard(i); st = L.get(i, 0); cur = None
        while i < n:
            if i in L or cur is None:
                o = L.get(i, 0); s2 = o | (cur if cur is not None else o)
                if cur is not None and s2 == o and i not in work: break     # nothing new here
                L[i] = s2; cur = s2; work.discard(i)
            a, mn, ops = insns[i]
            def go(t, cur=cur):
                j = ix.get(t) if start <= t < end else None
                if j is None: call(t, cur, True); return
                o = L.get(j)
                if o is None or o | cur != o: L[j] = (o or 0) | cur; work.add(j)
            if mn == 'bl':
                try: t = _label(ops)
                except ValueError: t = None
                if t is None: gm |= (cur >> 64) & ALL
                elif tr.plt.get(t) in NORETURN: gm |= (cur >> 64) & ARGS; break
                else: call(t, cur, False)
                cur = (cur & mask) | ALL << 128
            elif mn == 'blr' or mn.startswith('blra'):
                gm |= (cur >> 64) & ARGS
                u = mentioned(ops) & K; gc |= cur & u; du |= (cur >> 128) & u
                cur = (cur & mask) | ALL << 128
            elif mn == 'b':
                go(_label(ops)); break
            elif mn.startswith('b.') or mn.startswith('bc.') or mn in _CB:
                u = use_def(mn, ops if mn in _CB else '')[0]
                gc |= cur & u; gm |= (cur >> 64) & u; du |= (cur >> 128) & u
                go(_label(ops))
            elif mn in ('ret', 'retaa', 'retab'):
                u = mentioned(ops) & K; gc |= cur & u; du |= (cur >> 128) & u
                dret |= cur >> 128; break
            elif mn in ('br', 'braa', 'brab', 'braaz', 'brabz'):
                u = mentioned(ops) & K; gc |= cur & u; du |= (cur >> 128) & u
                tg = jt.get(a)
                if tg is None:
                    # through a loaded pointer: a tail call, or a jump to an address in here that data or an adr holds
                    # (elfmodel.extra_entries lists every such address)
                    gm |= (cur >> 64) & ARGS; dret |= cur >> 128
                    for t in tr.extra_entries.get(start, ()): go(t)
                else:
                    if tg == 'all':     # anywhere: inside (the dispatch targets) and outside (rt_call), so every register
                        gm |= (cur >> 64) & ALL; dret |= cur >> 128; tg = jt.get('in', ix)
                    for t in tg: go(t)
                break
            elif mn in ('udf', 'brk', 'hlt'): break
            elif mn in ('svc', 'hvc', 'smc'): gm |= (cur >> 64) & ALL
            else:
                u, d = use_def(mn, ops)
                if u: gc |= cur & u; gm |= (cur >> 64) & u; du |= (cur >> 128) & u
                if d: cur &= ~(d | d << 64 | d << 128)
            i += 1
        else:
            if cur is not None: call(end, cur, True)
    gc &= ALL
    return gc, gm & ALL, du & ALL, {t: (s & mask, (s >> 64) & mask, s >> 128) for t, s in calls.items()}, dret & ALL, tails

def saves(insns):
    """(callee-saved registers written, those of them whose first use is a save on the stack)"""
    w = s = seen = 0
    for a, mn, ops in insns:
        m = mentioned(ops) & CS & ~seen
        if m:
            seen |= m
            if mn in ('stp', 'str', 'stur') and '[sp' in ops: s |= m & mentioned(ops.split('[')[0])
        if '[' in ops and ('!' in ops or not ops.rstrip().endswith(']')): w |= mentioned(ops[ops.index('['):])      # base written back
        if mn in _CB or mn[:2] == 'b.' or mn in ('b', 'bl', 'blr', 'br', 'ret') or mn[:2] == 'st' and mn not in _STX: continue
        if mn in _D1 or mn in _D2 or mn in _STX:
            o = _split(ops); k = 2 if mn in _D2 else 1; w |= mentioned(','.join(o[:k]))
        elif mn not in ('cmp', 'cmn', 'tst', 'ccmp', 'ccmn', 'fcmp', 'fcmpe', 'fccmp', 'fccmpe'): w |= mentioned(ops)
    return w & CS, s

def summarize(tr, start, end, insns, noise, solve):
    """{start: scan} and, for functions entered in the middle too, {('X', start): scan from those entries}"""
    if not insns or noise: return {start: None}
    # The br targets come from the same plan the emitted code uses (arm64rec.br_plan): a br with known targets (a non-empty
    # table) goes there; a computed br without them ('all') can go to every dispatch target of the function and leave it
    # for any address, so every register counts; a br through a loaded pointer (None) is a tail call (x0-x8, v0-v7).
    # Until 2026-12-22 an empty flow result ("tail call") followed no target and kept no register (the Bink crash).
    jt = {}; brs = [i for i, x in enumerate(insns) if x[1] in ('br', 'braa', 'brab', 'braaz', 'brabz')]
    if brs:
        restricted, proven, _ = solve([insns[i][0] for i in brs])
        for i in brs:
            a = insns[i][0]
            if a in proven: jt[a] = sorted(proven[a])
            elif br_kind(insns, None, i) == 't': jt[a] = 'all'
        if restricted is not None: jt['in'] = sorted(t for t in restricted if t in set(x[0] for x in insns))
    sv = saves(insns)
    if 'all' in jt.values(): sv = (CS, 0)           # may continue in a fragment that changes any of them
    r = {start: scan(tr, [start], start, end, insns, jt) + sv}
    ex = sorted(tr.extra_entries.get(start, ()))
    if ex: r[('X', start)] = scan(tr, ex, start, end, insns, jt) + (sv[0], 0)      # (entered behind the saves)
    return r

def key(tr, t):
    """the scan that stands for code address t: a function start or the middle entries of a function; None = not known"""
    if t in tr.fstarts: return t
    k = tr.entry_owner.get(t)
    return ('X', k) if k is not None else None

def _graph(tr, summ):
    edges = {}; callers = {}
    for f, s in summ.items():
        if s is None: continue
        l = []
        for t, m in s[3].items():
            k = key(tr, t); k = k if k in summ else None
            l.append((k, t, m, t in s[5]))
            if k is not None: callers.setdefault(k, []).append(f)
        edges[f] = l
    return edges, callers

def _run(edges, callers, T, sh, off):
    work = set(edges)
    while work:
        f = work.pop(); v = T[f]
        for k, t, m, tail in edges[f]: v |= m[sh] & (T[k] if k is not None else (ALL if sh else 0))
        v &= ~off.get(f, 0)
        if v != T[f]:
            T[f] = v; work.update(callers.get(f, ()))

def close_m(tr, summ, hooks, full, C):
    """(M, B) for the current hooks"""
    edges, callers = _graph(tr, summ); hk = set(key(tr, h) for h in hooks)
    for f in full: hk |= {f, ('X', f)}
    M = {f: (ALL if s is None or f in hk else s[0] | s[1] | C[f]) for f, s in summ.items()}
    _run(edges, callers, M, 1, {})
    # a runtime hook may change registers of the calling function (the frame limit's does: x19, runtime/gfx_settings.c)
    B = {f: (CS if s is None or f in hk else s[6] & ~s[7]) for f, s in summ.items()}; work = set(edges)
    while work:
        f = work.pop(); v = B[f]
        for k, t, m, tail in edges[f]: v |= B[k] if k is not None else 0
        if f not in hk: v &= ~summ[f][7]
        if v != B[f]: B[f] = v; work.update(callers.get(f, ()))
    return M, B

def close_c(tr, summ):
    """(C, U, O): whole-game fixpoint over the scans"""
    edges, callers = _graph(tr, summ)
    # A compiled function cannot have a scratch register as a parameter. The pass finds some anyway: a value set and
    # used under the same condition looks unset on the path that mixes the two. Such a read is struck off for functions with
    # unwind info when the function has no direct caller, or a direct caller has no value there either.
    dead = {}; todo = set(f for f, s in summ.items() if s and not isinstance(f, tuple) and f in tr.fde_starts)
    while True:
        C = {f: (s[0] & ~dead.get(f, 0) if s else 0) for f, s in summ.items()}
        _run(edges, callers, C, 0, dead)
        und = {}
        for f, l in edges.items():
            for k, t, m, tail in l:
                if k is not None and C[k] & SCRATCH: und[k] = und.get(k, 0) | m[2] | m[0] & ~C[f]
        more = False
        for f in todo:
            x = C[f] & SCRATCH & (und.get(f, 0) if f in callers else ALL)
            if x: dead[f] = dead.get(f, 0) | x; more = True
        if not more: break
    U = {}; O = {}; work = set(edges)
    while work:
        f = work.pop(); s = summ[f]; u = s[2] | s[4] & O.get(f, 0)
        for k, t, m, tail in edges[f]:
            if k is not None: u |= m[2] & C[k] & (SCRATCH if k in tr.fde_starts else ALL)
            if tail: u |= m[2] & O.get(f, 0)
        if u: U[f] = u
        o = u | O.get(f, 0)
        for k, t, m, tail in edges[f]:
            want = o if tail else u
            if k is not None and want & ~O.get(k, 0):
                O[k] = O.get(k, 0) | want
                if k in edges: work.add(k)
    return C, U, O

class Live:
    """the finished tables, asked by the translator for every place that writes registers back"""
    def __init__(self, M, U, O, B): self.M, self.U, self.O, self.B = M, U, O, B
    def m(self, tr, t):
        if t in tr.plt: return ARGS
        k = key(tr, t)
        return ALL if k is None else self.M.get(k, ALL)
    def own(self, T, start): return T.get(start, 0) | T.get(('X', start), 0)
    def site(self, tr, start, mn, ops):
        """registers of K that have to be written back at this instruction of the function `start`; None = all"""
        if mn == 'bl':
            t = _label(ops)
            if tr.plt.get(t) in ('setjmp', '_setjmp', 'sigsetjmp'): return None
            return self.m(tr, t) | self.own(self.U, start)
        if mn == 'blr' or mn.startswith('blra'): return ARGS | self.own(self.U, start)
        if mn in ('ret', 'retaa', 'retab'): return self.own(self.O, start)
        if mn == 'b' or mn.startswith('b.') or mn.startswith('bc.') or mn in _CB:
            return self.m(tr, _label(ops)) | self.own(self.O, start) | self.own(self.U, start)
        return None
    def kept(self, tr, mn, ops):
        """callee-saved registers that stay in the caller's locals over this call"""
        if not KEEP: return 0
        if mn == 'bl':
            t = _label(ops)
            if t not in tr.plt:
                k = key(tr, t)
                return 0 if k is None else CS & ~self.B.get(k, CS)
        return CS
