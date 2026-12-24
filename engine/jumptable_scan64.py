"""Find proven MSVC x64 relative jump tables in the pinned image.

Accepted shape (register names vary; instructions between are allowed when
they do not disturb the proven values):

    cmp index, bound              ; or and index, mask
    ja default                    ; jae / jb / jbe with the matching edge
    lea base, [rip + disp]        ; must resolve to image base on every path
    [cdqe | movsxd | mov r32,r32 | movzx]   ; copies of the guarded index
    [movzx index, byte [base + sel + byte_rva]]   ; optional byte-index level
    mov{l,sxd} target, [base' + index*4 + table_rva]
    [lea base'', [rip + disp]]    ; base may be rematerialised in another reg
    add target, base''
    jmp target

Soundness rules (a table is emitted only when all hold):
  * the guard bounds the exact value used as the dword (or byte) index on
    EVERY direct-CFG path to the table read (all-paths backward proof through
    register copies/extensions; a 32-bit guard on a 64-bit index also needs
    every reaching definition to be a zero-extending 32-bit write);
  * both the table-read base and the add's base register hold the image base
    on every path (RIP-relative LEA, or a 64-bit copy of a proven base);
  * the load/add/jmp sequence is single-entry (every instruction after the
    table read has exactly one CFG predecessor);
  * the table (and byte table) are read-only image bytes not overlapping any
    decoded instruction of the owning function;
  * every entry is an instruction start inside the owning function: the .pdata
    function with all its CHAININFO fragments, or for a leaf function without
    .pdata, [entry, next .pdata start); an entry that fails rejects the table.

The bound proof also follows the index through calls when it is in a
non-volatile register, through `cmov` (both values bounded), and through
`lea idx, [k + disp]` where k holds one constant on every path; only where
that fails, the equal edge of `cmp idx, imm; je/jne` gives the exact value.

Owning functions: every .pdata chain group, plus every direct call/jmp target
outside .pdata (leaf functions), found transitively.  A leaf root must be an
instruction start of the linear decode of its gap between .pdata entries, and
its branch source must not lie in a proven table's bytes or inside an
instruction decoded on a path from a .pdata start.  A real branch that lands
inside the first instruction of a padded function start (after int3 padding,
16-byte aligned) seeds that start instead.  One leaf start with no direct
branch to it (0x1414e7830) is named explicitly.  Padded starts that nothing
branches to are scanned last, under extra checks (see the pass below).  The CFG of each function
is built by recursive descent; proven table edges are added and the scan is
repeated until it is stable, so nested switches reachable only through another
table's cases are proven too.  Every accepted table is re-verified against the
final CFG.

Output (unchanged format): functions[body_start][jmp] = targets for bodies
that the lifter can label locally (jmp reachable from body_start, all targets
inside that .pdata fragment / leaf window), and every target as an empty root.
"""
from __future__ import annotations
import bisect, hashlib, json, re, struct, sys

import pefile
import capstone
from capstone import x86
from cfg_reach64 import instruction_start_reason

if __name__ == '__main__':
    # The all-paths proofs recurse along CFG paths: run with a deep stack.
    import runpy, threading
    threading.stack_size(1 << 30); sys.setrecursionlimit(400000)
    _err = []
    def _inner():
        try: runpy.run_path(__file__, run_name='__jt_inner__')
        except BaseException as e: _err.append(e)
    _t = threading.Thread(target=_inner); _t.start(); _t.join()
    if _err: raise _err[0]
    sys.exit(0)


img, out = sys.argv[1], sys.argv[2]
only_func=int(sys.argv[3],0) if len(sys.argv)>3 else None
if hashlib.sha256(open(img,'rb').read()).hexdigest()!='9b0fc7880c4b12d436bfb59bcae64868f176dbc04010adbd9bc2ecb64bc8ed3f':
    raise SystemExit('pinned SkyrimSE.exe SHA-256 mismatch')
pe = pefile.PE(img, fast_load=True)
pe.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY['IMAGE_DIRECTORY_ENTRY_EXCEPTION']])
base = pe.OPTIONAL_HEADER.ImageBase
data = pe.get_memory_mapped_image()
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
md.detail = True
mdl = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)

# Lifter limit for an unchained leaf body (lift.body_limits_for_span(0)).
import os
DEBUG = bool(os.environ.get('JT_DEBUG'))
LEAF_MAP_SPAN = 16384
MAX_MAP_TARGETS = 256          # lift.Function rejects larger local target sets
# Registers a call may change.  Every proof that follows a value across a
# call (image_base_at, upper32_zero and the bound proof in bound_facts) takes
# the Windows x64 rule that a callee keeps rbx, rbp, rsi, rdi and r12-r15.
# Compiled code keeps it; a function with no .pdata may only skip the unwind
# info because it changes none of them.  Hand-written code that broke the
# rule without unwind info would make such a proof wrong; none is known in
# the game, and the bound proof is the place this matters most.
VOLATILE = ('rax','rcx','rdx','r8','r9','r10','r11')

# ---------------------------------------------------------------- .pdata model
ends = {}
frag_parent = {}
for entry in pe.DIRECTORY_ENTRY_EXCEPTION:
    b, e = entry.struct.BeginAddress, entry.struct.EndAddress
    if e <= b:
        continue
    ends[b] = max(e, ends.get(b, e))
    ui = getattr(entry, 'unwindinfo', None)
    if ui is not None and ui.Flags & 4:      # UNW_FLAG_CHAININFO
        try:
            frag_parent[b] = ui.get_chained_function_entry().struct.BeginAddress
        except Exception:
            pass
starts = sorted(ends)

def chain_root(b):
    seen = set()
    while b in frag_parent and b not in seen:
        seen.add(b); b = frag_parent[b]
    return b

groups = {}
for b in starts:
    groups.setdefault(chain_root(b), []).append(b)

def pdata_entry_of(rva):
    k = bisect.bisect_right(starts, rva)
    if k and starts[k-1] <= rva < ends[starts[k-1]]:
        return starts[k-1]
    return None

def next_pdata_start(rva):
    k = bisect.bisect_right(starts, rva)
    return starts[k] if k < len(starts) else None

text_ranges = []
for sec in pe.sections:
    if sec.Characteristics & 0x20000000 and sec.Name.rstrip(b'\0') == b'.text' and not sec.Characteristics & 0x80000000:
        text_ranges.append((sec.VirtualAddress, sec.VirtualAddress + sec.Misc_VirtualSize))

def in_text(rva):
    return any(lo <= rva < hi for lo, hi in text_ranges)

def in_readonly(rva, size):
    for sec in pe.sections:
        name = sec.Name.rstrip(b'\0').lower()
        lo = sec.VirtualAddress
        hi = lo + max(sec.Misc_VirtualSize, sec.SizeOfRawData)
        # .text (tables are often in a function's tail) and .rdata only; never
        # writable sections.
        if name in (b'.rdata',b'.text') and lo <= rva and rva + size <= hi and not (sec.Characteristics & 0x80000000):
            return True
    return False

_dcache = {}
def decode_at(va):
    ins = _dcache.get(va, 0)
    if ins != 0:
        return ins
    off = va - base
    ins = None
    if 0 <= off and off + 16 <= len(data):
        ins = next(md.disasm(bytes(data[off:off + 16]), va, count=1), None)
    if len(_dcache) > 400000:
        _dcache.clear()
    _dcache[va] = ins
    return ins

# ------------------------------------------------------------- register model
def reg_key(ins, reg):
    """Return the architectural GPR family, ignoring operand width."""
    name = ins.reg_name(reg)
    if name in ('eax','ebx','ecx','edx','esi','edi','esp','ebp'):
        name = 'r' + name[1:]
    elif name in ('ax','bx','cx','dx','si','di','sp','bp'):
        name = 'r' + name
    elif name[0] == 'r' and name[-1] in 'dwb' and name[1:-1].isdigit():
        name = name[:-1]
    elif len(name) == 2 and name[0] in 'abcd' and name[1] in 'lh':
        name = {'a':'rax','b':'rbx','c':'rcx','d':'rdx'}[name[0]]
    elif name in ('sil','dil','spl','bpl'):
        name = {'sil':'rsi','dil':'rdi','spl':'rsp','bpl':'rbp'}[name]
    return name

def is_high8(ins, reg):
    return ins.reg_name(reg) in ('ah','bh','ch','dh')

def writes_reg(ins, key):
    try:
        _, written = ins.regs_access()
        if any(reg_key(ins, r) == key for r in written):
            return True
    except Exception:
        return True                       # unknown: fail closed
    return bool(ins.operands and ins.operands[0].type == x86.X86_OP_REG
                and ins.operands[0].access & capstone.CS_AC_WRITE
                and reg_key(ins, ins.operands[0].reg) == key)

def reg_op(ins, n):
    ops = ins.operands
    return ops[n] if len(ops) > n and ops[n].type == x86.X86_OP_REG else None

COND_IN = {  # mnemonic -> (edge that is in bounds, bound adjustment)
    'ja': ('fall', 0), 'jae': ('fall', -1), 'jnb': ('fall', -1),
    'jbe': ('taken', 0), 'jb': ('taken', -1), 'jnae': ('taken', -1),
}
ENDS = ('ret', 'retf', 'ud2', 'int3', 'hlt')

# ------------------------------------------------------------------ CFG model
class CFG:
    """Recursive-descent CFG of one function, plus proven table edges."""
    def __init__(self, seeds, inside, table_edges):
        self.ins = {}; self.succ = {}
        work = list(seeds)
        while work:
            pc = work.pop()
            if pc in self.ins or not inside(pc):
                continue
            ins = decode_at(pc)
            if ins is None:
                continue
            self.ins[pc] = ins
            m = ins.mnemonic; fall = pc + ins.size; s = []
            op0 = ins.operands[0] if ins.operands else None
            if m in ENDS or m.startswith('rep') and m.endswith('ret'):
                pass
            elif m == 'jmp':
                if op0 is not None and op0.type == x86.X86_OP_IMM:
                    if inside(op0.imm): s = [op0.imm]
                else:
                    s = [t for t in table_edges.get(pc, ()) if inside(t)]
            elif m.startswith('j') or m in ('loop','loope','loopne'):
                if op0 is not None and op0.type == x86.X86_OP_IMM and inside(op0.imm): s.append(op0.imm)
                s.append(fall)
            else:
                s = [fall]
            self.succ[pc] = s
            work.extend(s)
        self.pred = {a: [] for a in self.ins}
        for pc, s in self.succ.items():
            for q in s:
                if q in self.pred and pc not in self.pred[q]:
                    self.pred[q].append(pc)
        self.occupied = set()
        for pc, ins in self.ins.items():
            self.occupied.update(range(pc, pc + ins.size))

    def mid_instruction(self, va):
        for d in range(1, 15):
            i = self.ins.get(va - d)
            if i is not None and i.size > d:
                return True
        return False

    def overlaps(self, va, size):
        return any(v in self.occupied for v in range(va, va + size))

def is_image_base_lea(ins, key):
    if ins.mnemonic != 'lea' or len(ins.operands) != 2: return False
    d, s = ins.operands
    if d.type != x86.X86_OP_REG or d.size != 8 or reg_key(ins, d.reg) != key or s.type != x86.X86_OP_MEM: return False
    m = s.mem
    return bool(m.base and reg_key(ins, m.base) == 'rip' and not m.index and ins.address + ins.size + m.disp == base)

def image_base_at(cfg, point, key, budget=None):
    """Every direct-CFG path to `point` (before it executes) leaves `key`
    holding the image base: a RIP-relative LEA of the image base, or a 64-bit
    register copy of a proven base.  Unknown writes, volatile calls and
    predecessor-free paths fail closed."""
    budget = budget if budget is not None else [max(20000, 4 * len(cfg.ins))]
    memo = {}; visiting = set(); defs = [False]
    def prove(pc, key):
        st = (pc, key)
        if st in memo: return memo[st]
        if st in visiting: return True
        budget[0] -= 1
        if budget[0] < 0: return False
        visiting.add(st); ins = cfg.ins[pc]; ok = False
        if writes_reg(ins, key):
            if is_image_base_lea(ins, key):
                ok = True; defs[0] = True
            elif (ins.mnemonic == 'mov' and len(ins.operands) == 2 and reg_op(ins, 0) and reg_op(ins, 1)
                  and ins.operands[0].size == 8 and ins.operands[1].size == 8):
                ok = at(pc, reg_key(ins, ins.operands[1].reg))
        elif ins.mnemonic == 'call' and key in VOLATILE:
            ok = False
        else:
            ok = at(pc, key)
        visiting.discard(st); memo[st] = ok
        return ok
    def at(pc, key):
        ps = cfg.pred.get(pc, ())
        return bool(ps) and all(prove(p, key) for p in ps)
    return at(point, key) and defs[0]

def upper32_zero(cfg, point, key):
    """Every path to `point` last wrote `key` so that its upper 32 bits are 0
    given a guard on its low 32 bits (32-bit write, or an extension to 64)."""
    memo = {}; visiting = set(); budget = [max(20000, 4 * len(cfg.ins))]
    def prove(pc):
        if pc in memo: return memo[pc]
        if pc in visiting: return True
        budget[0] -= 1
        if budget[0] < 0: return False
        visiting.add(pc); ins = cfg.ins[pc]
        if writes_reg(ins, key):
            op = reg_op(ins, 0)
            mine = op is not None and reg_key(ins, op.reg) == key and op.access & capstone.CS_AC_WRITE
            # A 32-bit destination zero-extends.  A sign- or zero-extension to
            # 64 bits also leaves the upper half equal to the extension of a
            # value whose low 32 bits the guard bounds below 2**31, so it is 0.
            ok = bool(mine and (op.size == 4 or (op.size == 8 and ins.mnemonic in ('movsxd', 'movsx', 'movzx'))))
            ok = ok or (ins.mnemonic == 'cdqe' and key == 'rax')
        elif ins.mnemonic == 'call':
            ok = key not in VOLATILE and at(pc)
        else:
            ok = at(pc)
        visiting.discard(pc); memo[pc] = ok
        return ok
    def at(pc):
        ps = cfg.pred.get(pc, ())
        return bool(ps) and all(prove(p) for p in ps)
    return at(point)

def reg_const(cfg, point, key):
    """The constant `key` holds at `point` on every path (last write a
    `mov reg, imm` or `xor reg, reg`, all equal), else None."""
    memo = {}; visiting = set(); budget = [max(20000, 4 * len(cfg.ins))]; vals = set()
    def prove(pc):
        if pc in memo: return memo[pc]
        if pc in visiting: return True
        budget[0] -= 1
        if budget[0] < 0: return False
        visiting.add(pc); ins = cfg.ins[pc]; ok = False
        if writes_reg(ins, key):
            d = reg_op(ins, 0); ops = ins.operands
            if d is not None and reg_key(ins, d.reg) == key and d.size in (4, 8):
                if ins.mnemonic == 'mov' and ops[1].type == x86.X86_OP_IMM and ops[1].imm >= 0:
                    vals.add(ops[1].imm); ok = True
                elif ins.mnemonic == 'xor' and ops[1].type == x86.X86_OP_REG and ops[1].reg == ops[0].reg:
                    vals.add(0); ok = True
        elif ins.mnemonic == 'call':
            ok = key not in VOLATILE and at(pc)
        else:
            ok = at(pc)
        visiting.discard(pc); memo[pc] = ok
        return ok
    def at(pc):
        ps = cfg.pred.get(pc, ())
        return bool(ps) and all(prove(p) for p in ps)
    if at(point) and len(vals) == 1:
        return vals.pop()
    return None

def reg_value(cfg, point, key):
    """The exact 64-bit value `key` holds at `point` on every path, else None.
    Each path's last write must be `mov reg, imm` (a 32-bit write zero-extends,
    a 64-bit immediate is sign-extended; values are unsigned) or `xor reg, reg`, and all must give
    the same value.  Calls keep only the non-volatile registers."""
    memo = {}; visiting = set(); budget = [max(20000, 4 * len(cfg.ins))]; vals = set()
    def prove(pc):
        if pc in memo: return memo[pc]
        if pc in visiting: return True
        budget[0] -= 1
        if budget[0] < 0: return False
        visiting.add(pc); ins = cfg.ins[pc]; ok = False
        if writes_reg(ins, key):
            d = reg_op(ins, 0); ops = ins.operands
            if (d is not None and reg_key(ins, d.reg) == key and d.size in (4, 8) and len(ops) == 2
                    and not is_high8(ins, d.reg)):
                mask = (1 << (8 * d.size)) - 1
                if ins.mnemonic == 'mov' and ops[1].type == x86.X86_OP_IMM:
                    vals.add(ops[1].imm & mask); ok = True
                elif ins.mnemonic == 'xor' and ops[1].type == x86.X86_OP_REG and ops[1].reg == ops[0].reg:
                    vals.add(0); ok = True
        elif ins.mnemonic == 'call':
            ok = key not in VOLATILE and at(pc)
        else:
            ok = at(pc)
        visiting.discard(pc); memo[pc] = ok
        return ok
    def at(pc):
        ps = cfg.pred.get(pc, ())
        return bool(ps) and all(prove(p) for p in ps)
    if at(point) and len(vals) == 1:
        return vals.pop()
    return None

EQ_EDGE = {'je': 'taken', 'jz': 'taken', 'jne': 'fall', 'jnz': 'fall'}

def guard_of(cfg, jcc, point, key, eq=False):
    """If the edge jcc->point is the in-bounds edge of `cmp key, imm; jcc`,
    return (bound, width, cmp_pc); 'out' for the out-of-bounds edge; else None.
    With eq, the equal edge of `cmp key, imm; je/jne` gives the exact value
    imm (the other edge says nothing: None)."""
    rule = COND_IN.get(jcc.mnemonic)
    if rule is None and eq and jcc.mnemonic in EQ_EDGE:
        rule = (EQ_EDGE[jcc.mnemonic], 0)
    if rule is None or not jcc.operands or jcc.operands[0].type != x86.X86_OP_IMM: return None
    taken_t = jcc.operands[0].imm; fall_t = jcc.address + jcc.size
    if taken_t == fall_t: return None
    edge = 'taken' if point == taken_t else 'fall' if point == fall_t else None
    if edge is None: return None
    ps = cfg.pred.get(jcc.address, ())
    if len(ps) != 1: return None
    c = cfg.ins[ps[0]]
    if c.address + c.size != jcc.address or c.mnemonic != 'cmp' or len(c.operands) != 2: return None
    lhs, rhs = c.operands
    if lhs.type != x86.X86_OP_REG or reg_key(c, lhs.reg) != key or is_high8(c, lhs.reg):
        return None
    if rhs.type == x86.X86_OP_IMM:
        imm = rhs.imm
    elif rhs.type == x86.X86_OP_REG and rhs.size == lhs.size and not is_high8(c, rhs.reg):
        # cmp idx, limit where limit holds the same constant on every path.
        imm = reg_const(cfg, c.address, reg_key(c, rhs.reg))
        if imm is None: return None
    else:
        return None
    if edge != rule[0]:
        return None if jcc.mnemonic in EQ_EDGE else 'out'
    imm = imm & ((1 << (8 * lhs.size)) - 1)   # unsigned compare
    b = imm + rule[1]
    if not 0 <= b < 4096: return 'out'
    return (b, lhs.size * 8, c.address)

def copy_alias(cfg, point, key):
    """(src_key, bits) when, on the single-entry straight line before `point`,
    `key` was last written by `mov key, src` (64- or 32-bit) and src was not
    written after that copy; else None."""
    cur = point; later = []
    for _ in range(16):
        ps = cfg.pred.get(cur, ())
        if len(ps) != 1: return None
        p = cfg.ins[ps[0]]
        if writes_reg(p, key):
            d, s = reg_op(p, 0), reg_op(p, 1)
            if (p.mnemonic == 'mov' and d is not None and s is not None and d.size == s.size and d.size in (4, 8)
                    and reg_key(p, d.reg) == key):
                sk = reg_key(p, s.reg)
                if sk != key and not any(writes_reg(x, sk) for x in later):
                    return sk, d.size * 8
            return None
        if p.mnemonic == 'call': return None
        later.append(p); cur = p.address
    return None

MEM_WRITERS = ('push', 'call', 'stosb', 'stosd', 'stosq', 'stosw', 'movsb', 'movsd', 'movsq', 'movsw')
def mem_guard(cfg, load_pc, load):
    """`cmp dword [M], imm; ja; ...; mov{l,sxd} r, [M]` on a single-entry
    straight line with no memory write, call, or write to M's registers in
    between: the loaded value is the guarded one.  Returns the bound."""
    m = load.operands[1].mem
    regs = {reg_key(load, r) for r in (m.base, m.index) if r}
    cur = load_pc
    for _ in range(12):
        ps = cfg.pred.get(cur, ())
        if len(ps) != 1: return None
        p = cfg.ins[ps[0]]
        if p.mnemonic.startswith('j') and p.mnemonic != 'jmp':
            rule = COND_IN.get(p.mnemonic)
            q = cfg.pred.get(p.address, ())
            if rule is None or len(q) != 1: return None
            c = cfg.ins[q[0]]
            if c.address + c.size != p.address or c.mnemonic != 'cmp' or len(c.operands) != 2: return None
            lhs, rhs = c.operands
            if lhs.type != x86.X86_OP_MEM or lhs.size != 4 or rhs.type != x86.X86_OP_IMM: return None
            lm = lhs.mem
            if (lm.base, lm.index, lm.scale, lm.disp, lm.segment) != (m.base, m.index, m.scale, m.disp, m.segment): return None
            taken_t = p.operands[0].imm; fall_t = p.address + p.size
            edge = 'taken' if cur == taken_t else 'fall' if cur == fall_t else None
            if edge != rule[0] or taken_t == fall_t: return None
            b = (rhs.imm & 0xffffffff) + rule[1]
            return b if 0 <= b < 4096 else None
        if p.mnemonic in MEM_WRITERS or p.mnemonic.startswith('rep') or p.mnemonic == 'jmp': return None
        if any(o.type == x86.X86_OP_MEM and o.access & capstone.CS_AC_WRITE for o in p.operands): return None
        if any(writes_reg(p, k) for k in regs): return None
        cur = p.address
    return None

def bound_facts(cfg, point, key, eq=False):
    """All-paths backward proof that the 64-bit value of `key` at `point` is
    bounded.  Returns a set of (bound, remap) facts, remap=(byte_table_rva,
    pc) when the value came through a guarded byte-table lookup; or None."""
    memo = {}; visiting = set(); budget = [max(20000, 8 * len(cfg.ins))]
    FAIL = None
    def through(pc, key, need, remap):
        # facts for value of key just BEFORE pc executes, using pc's preds
        ps = cfg.pred.get(pc, ())
        if not ps: return FAIL
        acc = set()
        for p in ps:
            pi = cfg.ins[p]
            if pi.mnemonic.startswith('j') and pi.mnemonic != 'jmp':
                g = guard_of(cfg, pi, pc, key, eq)
                gkey, gneed = key, need
                if g is None:
                    # The guard may test a register the index was copied from
                    # (mov rax, r8; cmp r8d, N; ja): same value at the guard.
                    al = copy_alias(cfg, pi.address, key)
                    if al is not None:
                        g = guard_of(cfg, pi, pc, al[0], eq)
                        gkey, gneed = al[0], min(need, al[1])
                if g == 'out': return FAIL
                if g is not None:
                    b, w, cpc = g
                    if w >= gneed or (w == 32 and gneed == 64 and upper32_zero(cfg, cpc, gkey)):
                        acc.add((b, remap)); continue
                    return FAIL
            r = step(p, key, need, remap)
            if r is FAIL: return FAIL
            acc |= r
        return acc
    def step(pc, key, need, remap):
        st = (pc, key, need, remap)
        if st in memo: return memo[st]
        if st in visiting: return set()
        budget[0] -= 1
        if budget[0] < 0: return FAIL
        visiting.add(st); r = FAIL; ins = cfg.ins[pc]; m = ins.mnemonic; ops = ins.operands
        if writes_reg(ins, key):
            d = reg_op(ins, 0); s = reg_op(ins, 1)
            dk = d is not None and reg_key(ins, d.reg) == key
            if m == 'cdqe' and key == 'rax':
                r = through(pc, 'rax', min(need, 32), remap)
            elif dk and m == 'movsxd' and s is not None and s.size == 4:
                r = through(pc, reg_key(ins, s.reg), min(need, 32), remap)
            elif dk and m == 'mov' and s is not None and d.size == s.size and d.size in (4, 8):
                r = through(pc, reg_key(ins, s.reg), min(need, d.size * 8), remap)
            elif (dk and m == 'movzx' and s is not None and d.size in (4, 8) and s.size in (1, 2)
                  and not is_high8(ins, s.reg)):
                r = through(pc, reg_key(ins, s.reg), min(need, s.size * 8), remap)
            elif dk and m == 'mov' and len(ops) == 2 and ops[1].type == x86.X86_OP_IMM and d.size in (4, 8) \
                    and 0 <= ops[1].imm < 4096:
                r = {(ops[1].imm, remap)}          # an exact constant selector
            elif dk and m == 'xor' and s is not None and ops[1].reg == ops[0].reg and d.size in (4, 8):
                r = {(0, remap)}
            elif (dk and m in ('mov', 'movsxd') and len(ops) == 2 and ops[1].type == x86.X86_OP_MEM
                  and ops[1].size == 4 and (d.size == 4 if m == 'mov' else d.size == 8)):
                b = mem_guard(cfg, pc, ins)
                r = {(b, remap)} if b is not None else FAIL
            elif dk and m == 'and' and len(ops) == 2 and ops[1].type == x86.X86_OP_IMM and d.size in (4, 8) \
                    and 0 <= ops[1].imm < 4096:
                r = {(ops[1].imm, remap)}
            elif (dk and m == 'movzx' and remap is None and d.size in (4, 8) and len(ops) == 2
                  and ops[1].type == x86.X86_OP_MEM and ops[1].size == 1):
                mm = ops[1].mem
                if mm.base and mm.index and mm.scale == 1 and mm.disp >= 0 and not mm.segment:
                    a, b2 = reg_key(ins, mm.base), reg_key(ins, mm.index)
                    if ins.reg_name(mm.index)[0] in 'r' and ins.reg_name(mm.base)[0] == 'r':
                        for bk, ik in ((a, b2), (b2, a)):
                            if bk != ik and image_base_at(cfg, pc, bk):
                                r = through(pc, ik, 64, (mm.disp, pc)); break
            elif (dk and m.startswith('cmov') and s is not None and d.size == s.size and d.size in (4, 8)
                  and not is_high8(ins, s.reg)):
                # The result is either the old value or the source (a 32-bit
                # cmov zero-extends in both cases): both must be bounded.
                w = min(need, d.size * 8)
                r1 = through(pc, key, w, remap)
                r2 = through(pc, reg_key(ins, s.reg), w, remap) if r1 is not FAIL else FAIL
                r = FAIL if r2 is FAIL else (r1 | r2)
            elif dk and m == 'lea' and d.size in (4, 8) and len(ops) == 2 and ops[1].type == x86.X86_OP_MEM:
                # lea idx, [k + disp] where k holds one known constant on
                # every path: the index is that exact constant.
                mm = ops[1].mem
                if mm.base and not mm.index and not mm.segment and reg_key(ins, mm.base) not in ('rip', key):
                    c = reg_value(cfg, pc, reg_key(ins, mm.base))
                    if c is not None:
                        v = (c + mm.disp) & ((1 << (8 * d.size)) - 1)
                        if 0 <= v < 4096: r = {(v, remap)}
        elif m == 'call':
            # The Windows x64 ABI keeps the non-volatile registers across a
            # call (image_base_at and upper32_zero rely on the same rule).
            r = through(pc, key, need, remap) if key not in VOLATILE else FAIL
        else:
            r = through(pc, key, need, remap)
        visiting.discard(st); memo[st] = r
        return r
    return through(point, key, 64, None)

def noreturn_trap(why):
    """cfg_reach64 treats an int3 met before joining the CFG as evidence of
    data.  A case block that ends `call <noreturn>; int3` (MSVC's range-check
    and invalid-parameter calls) is real code, and so is `jcc over; int3`
    (an inline debug break).  Accept those two shapes only: the instruction
    decoding to end exactly at the int3 is a call, or a jcc skipping it."""
    m = re.match(r'stream ends at 0x([0-9a-f]+) \(int3\)', why)
    if not m: return False
    trap = int(m.group(1), 16)
    for size in range(2, 16):
        i = decode_at(trap - size)
        if i is not None and i.size == size and i.mnemonic == 'call':
            return True
        # `jcc over; int3; over:` is an inline debug break, also real code.
        if (i is not None and i.size == size and i.mnemonic.startswith('j') and i.operands
                and i.operands[0].type == x86.X86_OP_IMM and i.operands[0].imm == trap + 1):
            return True
    return False

_byte_tables = {}     # jmp va -> (byte table rva, size), for the data check below

def table_info(cfg, jump, lo_hi_inside, lo, hi):
    """(table_rva, bound, targets, details) for a strongly proven dispatch."""
    op = reg_op(jump, 0)
    if op is None or op.size != 8: return 'not-reg'
    tkey = reg_key(jump, op.reg)
    # Single-entry tail: walk back to the add and the table load.
    cur = jump.address; add = load = None; seen = 0
    while seen < 12:
        ps = cfg.pred.get(cur, ())
        if len(ps) != 1: return 'multi-entry'
        p = cfg.ins[ps[0]]; seen += 1
        if writes_reg(p, tkey):
            d = reg_op(p, 0)
            if add is None:
                s = reg_op(p, 1)
                if not (p.mnemonic == 'add' and d is not None and s is not None and d.size == 8 and s.size == 8
                        and reg_key(p, d.reg) == tkey and reg_key(p, s.reg) != tkey):
                    return 'no-add'
                add = p
            else:
                if not (p.mnemonic in ('mov', 'movsxd') and d is not None and reg_key(p, d.reg) == tkey
                        and len(p.operands) == 2 and p.operands[1].type == x86.X86_OP_MEM and p.operands[1].size == 4):
                    return 'no-load'
                if p.mnemonic == 'mov' and d.size != 4: return 'no-load'
                if p.mnemonic == 'movsxd' and d.size != 8: return 'no-load'
                load = p; break
        elif p.mnemonic == 'call':
            return 'call-in-tail'
        cur = p.address
    if load is None: return 'no-load'
    mm = load.operands[1].mem
    if not (mm.base and mm.index and mm.scale == 4 and not mm.segment and mm.disp >= 0): return 'load-shape'
    if load.reg_name(mm.index)[0] != 'r' or load.reg_name(mm.base)[0] != 'r': return 'load-shape'
    bkey, ikey = reg_key(load, mm.base), reg_key(load, mm.index)
    if bkey == ikey or 'rip' in (bkey, ikey): return 'load-shape'
    table_rva = mm.disp
    if not in_readonly(table_rva, 4): return 'table-section'
    if not image_base_at(cfg, load.address, bkey): return 'base-load'
    akey = reg_key(add, add.operands[1].reg)
    if not image_base_at(cfg, add.address, akey): return 'base-add'
    facts = bound_facts(cfg, load.address, ikey)
    if not facts:
        # Only where the plain proof fails, also use `cmp idx, imm; je/jne`
        # (the equal edge fixes the value), so no earlier table changes.
        facts = bound_facts(cfg, load.address, ikey, eq=True)
    if not facts: return 'no-bound'
    remaps = {f[1] for f in facts}
    if len(remaps) != 1: return 'mixed-remap'
    remap = remaps.pop(); bound = max(f[0] for f in facts)
    if remap is not None:
        brva = remap[0]
        if not in_readonly(brva, bound + 1) or cfg.overlaps(base + brva, bound + 1): return 'byte-table'
        count = max(data[brva:brva + bound + 1]) + 1
        _byte_tables[jump.address] = (brva, bound + 1)
    else:
        count = bound + 1
    if count <= 0 or count > 4096 or not in_readonly(table_rva, 4 * count): return 'table-size'
    if cfg.overlaps(base + table_rva, 4 * count): return 'table-in-code'
    signed = load.mnemonic == 'movsxd'
    targets = set()
    for k in range(count):
        rel = struct.unpack_from('<i' if signed else '<I', data, table_rva + 4 * k)[0]
        t = base + rel
        if not lo_hi_inside(t): return 'entry-outside'
        if decode_at(t) is None: return 'entry-decode'
        if cfg.mid_instruction(t): return 'entry-mid'
        targets.add(t)
    starts_set = set(cfg.ins)
    for t in targets:
        why = instruction_start_reason(decode_at, t, starts_set, lo, hi)
        if why is not None and noreturn_trap(why):
            why = None
        if why is not None:
            if DEBUG: print('entry-gate', hex(jump.address), hex(t), why, file=sys.stderr)
            return 'entry-gate'
    section = pe.get_section_by_rva(table_rva).Name.rstrip(b'\0').decode('ascii', 'replace')
    return table_rva, bound, sorted(targets), {'base': hex(base), 'count': count,
                                               'byte_index': remap is not None, 'section': section}

def indirect_jumps(cfg):
    return sorted(pc for pc, i in cfg.ins.items()
                  if i.mnemonic == 'jmp' and i.operands and i.operands[0].type == x86.X86_OP_REG)

def analyse(seeds, inside, lo, hi):
    """Fixpoint over one function: returns ({jmp: proof}, cfg, rejections)."""
    accepted = {}
    for _ in range(16):
        cfg = CFG(seeds, inside, {j: p[2] for j, p in accepted.items()})
        new = {}; rej = {}
        for j in indirect_jumps(cfg):
            p = table_info(cfg, cfg.ins[j], inside, lo, hi)
            if isinstance(p, str): rej[j] = p
            else: new[j] = p
        if new.keys() == accepted.keys() and all(new[j][2] == accepted[j][2] for j in new):
            return accepted, cfg, rej
        if not (accepted.keys() - new.keys()):
            accepted = new; continue
        accepted = new                     # some proof was lost: iterate on
    # No stable point within the budget: keep only self-consistent proofs.
    while True:
        cfg = CFG(seeds, inside, {j: p[2] for j, p in accepted.items()})
        keep = {j: p for j, p in accepted.items() if j in cfg.ins and not isinstance(table_info(cfg, cfg.ins[j], inside, lo, hi), str)}
        if keep.keys() == accepted.keys():
            rej = {j: 'unstable' for j in indirect_jumps(cfg) if j not in keep}
            return keep, cfg, rej
        accepted = keep

def body_map(key, lo, hi, accepted):
    """Tables the lifter can label in the body starting at `key`, bounded by
    [lo, hi): the jmp is reachable from key and all targets are inside."""
    inside = lambda va: lo <= va < hi
    ok = {j: p for j, p in accepted.items() if inside(j) and len(p[2]) <= MAX_MAP_TARGETS and all(inside(t) for t in p[2])}
    inc = {}
    while True:
        cfg = CFG([key], inside, {j: ok[j][2] for j in inc})
        nxt = {j for j in ok if j in cfg.ins}
        if nxt == set(inc): return {j: ok[j] for j in inc}
        inc = {j: True for j in nxt}

# ------------------------------------------- helpers for leaf root discovery
def outside_pdata(rva):
    return pdata_entry_of(rva) is None

br_re = re.compile(r'^0x([0-9a-f]+)$')

# ----------------------------------------------------------------- main scan
has_jmpreg = re.compile(rb'\xff[\xe0-\xe7]')
result = {}; proven = []
stats = {'indirect_jmps': 0, 'proven_tables': 0, 'targets': 0, 'rejected': 0, 'pruned': 0}
extra = {'leaf_roots': 0, 'leaf_jmps': 0, 'leaf_tables': 0, 'roots_only_tables': 0, 'reasons': {}}
seen_jumps = {}
rej_log = {}

def emit(unit_kind, accepted, rej, maps):
    for j, why in rej.items():
        if j in seen_jumps: continue
        seen_jumps[j] = False
        stats['indirect_jmps'] += 1; stats['rejected'] += 1
        extra['reasons'][why] = extra['reasons'].get(why, 0) + 1
        rej_log[j] = why
        if unit_kind == 'leaf': extra['leaf_jmps'] += 1
    for j, (table_rva, bound, targets, details) in sorted(accepted.items()):
        key = maps.get(j)
        if key is not None:
            result.setdefault(hex(key), {})[hex(j)] = [hex(t) for t in targets]
        if seen_jumps.get(j):
            continue
        if j in seen_jumps:            # was rejected from another root, now proven
            stats['rejected'] -= 1; stats['indirect_jmps'] -= 1
            if unit_kind == 'leaf': extra['leaf_jmps'] -= 1
        seen_jumps[j] = True
        stats['indirect_jmps'] += 1; stats['proven_tables'] += 1; stats['targets'] += len(targets)
        if unit_kind == 'leaf': extra['leaf_jmps'] += 1; extra['leaf_tables'] += 1
        if key is None: extra['roots_only_tables'] += 1
        fkey = key if key is not None else owner_of(j)
        proven.append({'function': hex(fkey), 'jump': hex(j), 'table_rva': hex(table_rva),
                       'bound': bound, 'unique_targets': len(targets), **details})
        for t in targets: result.setdefault(hex(t), {})

path_ins = {}        # rva -> size of every instruction decoded on a path from a .pdata start
analysed = set()     # chain roots whose CFG the table scan built (their path_ins is exact)
data_ranges = []     # [lo, hi) rvas of the proven tables' bytes

_owner = {}
def owner_of(j):
    return _owner.get(j, j)

for root, frags in sorted(groups.items()):
    frags = sorted(frags)
    if only_func is not None and only_func - base not in frags: continue
    if not any(has_jmpreg.search(bytes(data[f:ends[f]])) for f in frags): continue
    rngs = [(base + f, base + ends[f]) for f in frags]
    inside = lambda va, rngs=rngs: any(a <= va < b for a, b in rngs)
    lo, hi = min(a for a, _ in rngs), max(b for _, b in rngs)
    accepted, cfg, rej = analyse([base + root], inside, lo, hi)   # fragments are reached by branches; a fragment may be table data
    analysed.add(root)
    for pc, ins in cfg.ins.items(): path_ins[pc - base] = ins.size
    for j, (table_rva, bound, targets, details) in accepted.items():
        data_ranges.append((table_rva, table_rva + 4 * details['count']))
        if j in _byte_tables:
            brva, bsize = _byte_tables[j]
            data_ranges.append((brva, brva + bsize))
    maps = {}
    for f in frags:
        fb, fe = base + f, base + ends[f]
        if base + f == 0x1410c5600: fe = min(fe, 0x1410c5807)   # lift_target's local_end override
        for j in body_map(fb, fb, fe, accepted): maps[j] = fb
    for j in list(accepted) + list(rej):
        e = pdata_entry_of(j - base)
        _owner[j] = base + e if e is not None else base + root
    emit('pdata', accepted, rej, maps)

# --------------------------------------------------------- leaf root discovery
# Runs after the .pdata scan, so that branches "decoded" from table bytes or
# from the middle of real instructions do not seed leaf functions.

def lite_paths(frags):
    """Add to path_ins the instructions reached by a quick recursive decode of
    a .pdata chain group the table scan did not analyse (it has no indirect
    jmp through a register, so no table edges are missing): from every
    fragment start, following direct branches that stay inside the group's
    fragments and falling through calls."""
    rngs = sorted((f, ends[f]) for f in frags)
    rlo = [a for a, _ in rngs]
    pending = list(frags)
    while pending:
        pc = pending.pop()
        if pc in path_ins: continue
        k = bisect.bisect_right(rlo, pc)
        if not k or pc >= rngs[k - 1][1]: continue
        for addr, size, mn, ops in mdl.disasm_lite(bytes(data[pc:rngs[k - 1][1]]), base + pc):
            r = addr - base
            if r in path_ins: break
            path_ins[r] = size
            if mn.startswith('j') or mn in ('loop', 'loope', 'loopne'):
                mt = br_re.match(ops)
                if mt: pending.append(int(mt.group(1), 16) - base)
                if mn == 'jmp': break
            elif mn in ENDS: break

for root, frags in groups.items():
    if root not in analysed: lite_paths(frags)

_merged = []
for lo_, hi_ in sorted(data_ranges):
    if _merged and lo_ <= _merged[-1][1]: _merged[-1][1] = max(_merged[-1][1], hi_)
    else: _merged.append([lo_, hi_])
_merged_lo = [lo_ for lo_, _ in _merged]

def in_data(rva, size):
    """True when [rva, rva+size) touches a proven table's bytes, or when rva
    is not an instruction start but falls inside an instruction decoded on a
    path from a .pdata start (the table scan's CFG for the functions it
    analysed, lite_paths for every other .pdata function)."""
    k = bisect.bisect_right(_merged_lo, rva + size - 1)
    if k and _merged[k - 1][1] > rva: return True
    if rva in path_ins: return False
    for d in range(1, 15):
        sz = path_ins.get(rva - d)
        if sz is not None and sz > d: return True
    return False

_max_end = []        # _max_end[k] = the furthest end among starts[0..k]
for b in starts: _max_end.append(max(ends[b], _max_end[-1]) if _max_end else ends[b])
_gap_starts = {}
def gap_starts(rva):
    """Instruction starts of the linear decode of the gap between .pdata
    entries that holds rva: from the furthest end of the entries before it to
    the next .pdata start.  Proven table bytes in the gap are stepped over,
    so the decode after a table starts at the table's end."""
    k = bisect.bisect_right(starts, rva)
    g0 = _max_end[k - 1] if k else text_ranges[0][0]
    if g0 > rva: g0 = rva
    g1 = next_pdata_start(rva)
    got = _gap_starts.get((g0, g1))
    if got is None:
        got = {}; pc = g0; prev = None
        while pc < g1:
            m = bisect.bisect_right(_merged_lo, pc)
            if m and _merged[m - 1][1] > pc:     # inside table bytes: skip them
                pc = _merged[m - 1][1]; prev = None
                continue
            stop = min(g1, _merged_lo[m]) if m < len(_merged_lo) else g1
            n = 0
            for addr, size, mn, ops in mdl.disasm_lite(bytes(data[pc:stop]), base + pc):
                r = addr - base
                # padded: a function start by layout (after int3 padding, 16-byte aligned)
                got[r] = (size, prev == 'int3' and mn != 'int3' and r % 16 == 0)
                pc = r + size; n += 1; prev = mn
            if not n: pc += 1; prev = None   # undecodable byte: step over it
        _gap_starts[(g0, g1)] = got
    return got

def padded_start_over(r):
    """The padded function start whose first instruction covers rva r (r is
    not an instruction start), or None."""
    got = gap_starts(r)
    for d in range(1, 15):
        hit = got.get(r - d)
        if hit is not None:
            return r - d if hit[0] > d and hit[1] else None
    return None

def leaf_window(r):
    return in_text(r) and outside_pdata(r) and next_pdata_start(r) is not None

def good_seed(r):
    """A leaf root must be outside .pdata, in .text, before some .pdata start,
    and an instruction start of its gap's own decode."""
    return leaf_window(r) and r in gap_starts(r)

leaf_roots = set()
branch_hits = set()   # rvas outside .pdata that a real direct branch in .pdata code targets
for b in starts:
    code = bytes(data[b:ends[b]])
    for addr, size, mn, ops in mdl.disasm_lite(code, base + b):
        if not (mn in ('call', 'jmp') or mn.startswith('j')): continue
        mt = br_re.match(ops)
        if not mt: continue
        r = int(mt.group(1), 16) - base
        if in_data(addr - base, size): continue    # not a real branch
        if outside_pdata(r): branch_hits.add(r)
        if good_seed(r):
            leaf_roots.add(r)
        elif leaf_window(r):
            # A real branch into the middle of a padded function start's first
            # instruction seeds that start.
            s = padded_start_over(r)
            if s is not None: leaf_roots.add(s)
# Leaf starts no direct branch reaches, added by hand after checking the
# disassembly.  0x1414e7830 (mov r9,rdx after int3 padding) owns the proven
# table at 0x1414e784f; the sweep finds no real direct branch to it.  The one branch landing
# near it is a "jne" decoded from table bytes at 0x1414e77e1, which is not
# evidence, so the start is named here instead.
for va in (0x1414e7830,):
    if good_seed(va - base): leaf_roots.add(va - base)
# Transitive closure through leaf code (recursive descent, lite).
work = sorted(leaf_roots); leaf_seen = set()
while work:
    r = work.pop()
    if r in leaf_seen: continue
    leaf_seen.add(r)
    hi_r = next_pdata_start(r)
    pending = [r]; done = set()
    while pending:
        pc = pending.pop()
        if pc in done or not (r <= pc < hi_r): continue
        done.add(pc)
        it = next(mdl.disasm_lite(bytes(data[pc:pc + 16]), base + pc, count=1), None)
        if it is None: continue
        _, size, mn, ops = it
        mt = br_re.match(ops) if (mn.startswith('j') or mn in ('call', 'loop', 'loope', 'loopne')) else None
        tgt = int(mt.group(1), 16) - base if mt else None
        if tgt is not None and mn in ('call', 'jmp') and not (r <= tgt < hi_r):
            if tgt not in leaf_roots and good_seed(tgt):
                leaf_roots.add(tgt); work.append(tgt)
        if mn in ENDS: continue
        if mn == 'jmp':
            if tgt is not None: pending.append(tgt)
            continue
        if tgt is not None and mn != 'call': pending.append(tgt)
        pending.append(pc + size)
extra['leaf_roots'] = len(leaf_roots)
leaf_covered = set()  # every instruction (va) of the leaf scans' CFGs
for r in sorted(leaf_roots):
    if only_func is not None and only_func - base != r: continue
    lo, hi = base + r, base + next_pdata_start(r)
    inside = lambda va, lo=lo, hi=hi: lo <= va < hi
    accepted, cfg, rej = analyse([lo], inside, lo, hi)
    leaf_covered.update(cfg.ins)
    if not accepted and not rej: continue
    maps = {j: lo for j in body_map(lo, lo, min(hi, lo + LEAF_MAP_SPAN), accepted)}
    for j in list(accepted) + list(rej): _owner.setdefault(j, lo)
    emit('leaf', accepted, rej, maps)

# ------------------------------------- unreferenced padded leaf starts
# Leaf functions reached only through pointers (vtables, callbacks) have no
# direct branch to them, so the discovery above never seeds them.  A padded
# start (int3 padding up to 16-byte alignment) is taken as such a function's
# entry only when all of these hold, else nothing is emitted for it:
#  * the padding follows a ret or jmp (or begins the gap), so it is the end
#    of the code before, not a `call <noreturn>; int3` inside a function;
#  * no instruction it reaches was decoded by an earlier .pdata or leaf scan;
#  * a table is proven in its CFG by the same all-paths rules as above;
#  * no direct branch from code outside its CFG (.pdata code, or any linear
#    decode of the gaps other than proven table bytes) lands on any
#    of its instructions or inside one, other than the start itself, and no
#    case target or body start emitted so far is one of its instructions;
#  * padding that follows table bytes counts only after a proven table.
# The tables found here use the leaf window [start, next .pdata start).
gap_list = []
_prev_end = text_ranges[0][0]
for k, b in enumerate(starts):
    if b > _prev_end: gap_list.append((_prev_end, b))
    _prev_end = max(_prev_end, ends[b])
gap_hits = {}         # rva -> source rvas, every direct branch of the gaps' linear decodes
gap_code = {}         # gap start -> [(rva, size, mnemonic)] in order
for g0, g1 in gap_list:
    got = gap_starts(g0); seq = []
    for r in sorted(got):
        it = next(mdl.disasm_lite(bytes(data[r:r + 16]), base + r, count=1), None)
        if it is None: continue
        _, size, mn, ops = it
        seq.append((r, size, mn))
        if mn in ('call', 'jmp', 'loop', 'loope', 'loopne') or mn.startswith('j'):
            mt = br_re.match(ops)
            if mt: gap_hits.setdefault(int(mt.group(1), 16) - base, []).append(r)
    gap_code[g0] = seq
pad_roots = 0
ENDING = ('ret', 'retf', 'jmp')
table_ends = {}       # (end // 64) -> ends of every proven table's bytes (dword and byte tables)
table_spans = set()   # [lo, hi) of every proven table's bytes
def note_table_ends():
    for p in proven:
        t = int(p['table_rva'], 16)
        spans = [(t, t + 4 * p['count'])]
        bt = _byte_tables.get(int(p['jump'], 16))
        if bt is not None: spans.append((bt[0], bt[0] + bt[1]))
        for a, e in spans:
            table_ends.setdefault(e // 64, set()).add(e); table_spans.add((a, e))
note_table_ends()
pad_why = {}
PAD_ROOTS = not os.environ.get('JT_NO_PAD_ROOTS')   # JT_NO_PAD_ROOTS=1 skips this pass
def start_kind(seq, n, g0):
    """Why seq[n] (16-byte aligned, not int3) may begin a function, or None:
    the gap's start (a .pdata function ends there), int3 padding after a
    ret/jmp, after the gap's start or after a proven table's bytes.  An
    aligned instruction right after a ret/jmp with no padding is not taken:
    inside a function that is often just a block, and its own start is the
    one place a branch may land unchecked."""
    r = seq[n][0]
    if n == 0 and r == g0: return 'gap start'      # right after a .pdata function's end
    if n and seq[n - 1][2] == 'int3':
        m = n - 1
        while m >= 0 and seq[m][2] == 'int3': m -= 1
        if m >= 0 and seq[m][2] in ENDING and seq[m][0] + seq[m][1] == seq[m + 1][0]: return 'padding'
        if m < 0 and seq[0][0] == g0: return 'padding'
    if after_table(r): return 'after table'
    return None

def after_table(r):
    """r is a proven table's end, or only int3 padding lies between the two."""
    return any(e <= r < e + 64 and all(x == 0xcc for x in data[e:r])
               for k in (r // 64, r // 64 - 1) for e in table_ends.get(k, ()))

def try_start(r, g1):
    """Scan a candidate start; emit its tables when every check holds."""
    global pad_roots
    if r in leaf_roots or r in path_ins or base + r in leaf_covered:
        if DEBUG: pad_why[r] = 'known'
        return False
    lo, hi = base + r, base + g1
    inside = lambda va, lo=lo, hi=hi: lo <= va < hi
    # table_info notes byte tables for every jump it tries; a candidate that
    # is turned down must not leave its notes behind (it may have re-tried a
    # jump proven elsewhere, with another bound).
    saved_bt = dict(_byte_tables)
    def turn_down(why):
        _byte_tables.clear(); _byte_tables.update(saved_bt)
        if DEBUG and why: pad_why[r] = why
        return False
    accepted, cfg, rej = analyse([lo], inside, lo, hi)
    if not accepted: return turn_down(None)
    if any(pc - base in path_ins or pc in leaf_covered for pc in cfg.ins):
        return turn_down('shared code')
    # The final analyse round proved each accepted jump, so its byte table
    # note (only where that proof used one) is the current one.
    for j in accepted:
        if not accepted[j][3]['byte_index']: _byte_tables.pop(j, None)
    own = [(t, t + 4 * d['count']) for _, (t, _, _, d) in accepted.items()]
    own += [(_byte_tables[j][0], _byte_tables[j][0] + _byte_tables[j][1]) for j in accepted if j in _byte_tables]
    def outside_src(q):
        # A "branch" decoded from proven table bytes (this one's or any
        # other's) is data, not a way in.
        return (base + q not in cfg.ins and not any(a <= q < b for a, b in own)
                and not any(a <= q < b for a, b in table_spans))
    for pc, ins in cfg.ins.items():
        for q in range(pc - base, pc - base + ins.size):
            if q == r: continue
            if q in branch_hits or any(outside_src(x) for x in gap_hits.get(q, ())):
                return turn_down('entered at %x' % (base + q))
    # A case target of a table proven elsewhere is a way in too.
    hit = next((pc for pc in cfg.ins if pc != lo and hex(pc) in result), None)
    if hit is not None:
        return turn_down('table target %x' % hit)
    pad_roots += 1
    leaf_covered.update(cfg.ins)
    maps = {j: lo for j in body_map(lo, lo, min(hi, lo + LEAF_MAP_SPAN), accepted)}
    for j in list(accepted) + list(rej): _owner.setdefault(j, lo)
    emit('leaf', accepted, rej, maps)
    note_table_ends()
    return True

tried = set()
for _round in range(8 if PAD_ROOTS else 0):
    found = False
    for g0, g1 in gap_list:
        seq = gap_code[g0]
        cands = []
        for n, (r, size, mn) in enumerate(seq):
            if mn == 'int3' or r % 16 or r in tried: continue
            why = start_kind(seq, n, g0)
            if why is None:
                if DEBUG: pad_why[r] = 'not a start'
                continue
            cands.append(r)
        # A proven table's end (after any int3 padding) that the gap's decode
        # did not reach, because the table bytes decoded as something else.
        for k in range(g0 // 64, (g1 + 63) // 64):
            for e in table_ends.get(k, ()):
                r = (e + 15) & ~15
                if g0 <= e and r < g1 and r not in tried and after_table(r) and data[r] != 0xcc:
                    cands.append(r)
        # Each start is tried with the code up to the next start.
        cands = sorted(set(cands))
        for r in cands:
            if only_func is not None and only_func - base != r: continue
            if r in tried: continue
            k = bisect.bisect_right(cands, r)
            stop = cands[k] if k < len(cands) else g1
            if not has_jmpreg.search(bytes(data[r:stop])): continue
            tried.add(r)
            if try_start(r, g1): found = True
    if not found: break
extra['pad_roots'] = pad_roots
if DEBUG:
    for r, why in sorted(pad_why.items()): print('pad-skip', hex(base + r), why, file=sys.stderr)

json.dump({'functions':result,'bounded_readonly_original_tables_only':True,'proven':proven},open(out,'w'))
print(json.dumps(stats),'functions',len(result))
print(json.dumps(extra), file=sys.stderr)
import os
if os.environ.get('JT_REJ'):
    json.dump({hex(j): w for j, w in rej_log.items() if not seen_jumps.get(j)}, open(os.environ['JT_REJ'], 'w'))
