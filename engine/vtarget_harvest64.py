#!/usr/bin/env python3
"""Read-only PE64 AOT-root discovery; never rewrites an indirect call or jump.

RTTI provenance is structural (MSVC x64 image-relative COL + CHD + type name).
A slot-offset match at an indirect call is only a candidate set: it cannot prove
which dynamic receiver/vtable reaches the site. Reports keep that uncertainty.
Generated reports/configs contain private image addresses and belong outside Git.
"""
from __future__ import annotations
import argparse
import bisect
import csv
import hashlib
import json
import multiprocessing
import re
import struct
from pathlib import Path

MAIN_SHA = '9b0fc7880c4b12d436bfb59bcae64868f176dbc04010adbd9bc2ecb64bc8ed3f'


def sections(im):
    for s in im.pe.sections:
        yield (im.base + s.VirtualAddress,
               im.base + s.VirtualAddress + min(s.Misc_VirtualSize, s.SizeOfRawData),
               s.Name.rstrip(b'\0').decode('ascii', errors='replace'), s.Characteristics)


def in_data(im, address, size, readonly=False):
    return any(lo <= address and address + size <= hi and not flags & 0x20000000
               and (not readonly or not flags & 0x80000000)
               for lo, hi, _, flags in sections(im))


def unpack(im, fmt, address):
    return struct.unpack(fmt, im.read(address, struct.calcsize(fmt)))


def col_info(im, address):
    """Validate the x64 (signature=1) COL, not a 32-bit absolute RTTI layout."""
    if not in_data(im, address, 24, True):
        return None
    signature, offset, cd_offset, type_rva, hierarchy_rva, self_rva = unpack(im, '<6I', address)
    if signature != 1 or im.base + self_rva != address:
        return None
    td, chd = im.base + type_rva, im.base + hierarchy_rva
    if not in_data(im, td, 21) or not in_data(im, chd, 16, True):
        return None
    sig, attrs, bases, array_rva = unpack(im, '<4I', chd)
    if sig != 0 or attrs & ~7 or not 1 <= bases <= 65536:
        return None
    array = im.base + array_rva
    if not in_data(im, array, bases * 4, True):
        return None
    # The first base descriptor must describe this complete type.
    first = im.base + unpack(im, '<I', array)[0]
    if not in_data(im, first, 24, True) or unpack(im, '<I', first)[0] != type_rva:
        return None
    # Bounded NUL-terminated MSVC class/struct type-descriptor name.
    name = bytearray()
    for i in range(1024):
        if not in_data(im, td + 16 + i, 1):
            return None
        b = im.read(td + 16 + i, 1)[0]
        if not b:
            break
        name.append(b)
    else:
        return None
    if not (name.startswith(b'.?AV') or name.startswith(b'.?AU')) or not name.endswith(b'@@'):
        return None
    try:
        name = name.decode('ascii')
    except UnicodeDecodeError:
        return None
    return {'col': hex(address), 'type_descriptor': hex(td), 'type': name,
            'hierarchy': hex(chd), 'offset': offset, 'cd_offset': cd_offset}


def harvest_vtables(im):
    # Scan .rdata qwords for COL references. Never treat a code pointer as a COL.
    cache, candidates = {}, {}
    for lo, hi, name, flags in sections(im):
        if name != '.rdata' or flags & (0x20000000 | 0x80000000):
            continue
        for address in range((lo + 7) & ~7, hi - 7, 8):
            value = unpack(im, '<Q', address)[0]
            if not in_data(im, value, 24, True):
                continue
            if value not in cache:
                cache[value] = col_info(im, value)
            if cache[value] is not None:
                candidates[address] = cache[value]
    result = []
    for ref, info in sorted(candidates.items()):
        slots, cursor = [], ref + 8
        # A following COL-reference qword is a hard boundary, as is any non-code
        # pointer. No fixed slot-count cap silently truncates a large vtable.
        while in_data(im, cursor, 8, True) and cursor not in candidates:
            target = unpack(im, '<Q', cursor)[0]
            if not im.executable(target):
                break
            slots.append(hex(target))
            cursor += 8
        if slots:
            result.append(dict(info, address=hex(ref + 8), slots=slots, end=hex(cursor)))
    return result


def code_references(im):
    """Linear-sweep LEA/MOV address references, explicitly candidate evidence.

    Only complete 64-bit RIP-relative LEA or MOV-immediate operands qualify.
    Decoder resynchronisation may cross embedded data: admission later uses
    the bundle's independent instruction-start validator for each target.
    """
    import capstone
    from capstone import x86
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    md.skipdata = True
    for lo, hi in im.code:
        for pc, size, mnemonic, operands in md.disasm_lite(im.read(lo, hi - lo), lo):
            if mnemonic not in ('lea', 'mov', 'movabs'):
                continue
            # Fast text filter avoids constructing millions of detailed objects.
            if mnemonic == 'lea' and 'rip' not in operands:
                continue
            if mnemonic != 'lea' and ', 0x' not in operands:
                continue
            try:
                ins = im.decode(pc)
            except ValueError:
                continue
            if len(ins.operands) != 2:
                continue
            dst, src = ins.operands
            if mnemonic == 'lea' and dst.size == 8 and src.type == x86.X86_OP_MEM:
                m = src.mem
                if m.base == x86.X86_REG_RIP and not m.index and not m.segment:
                    yield pc, pc + size + m.disp, 'lea-rip'
            elif src.type == x86.X86_OP_IMM and src.size == 8:
                yield pc, src.imm & ((1 << 64) - 1), 'mov-imm64'


def harvest_pointer_tables(im, references):
    tables, direct = {}, {}
    for pc, address, kind in references:
        evidence = {'pc': hex(pc), 'kind': kind, 'address': hex(address)}
        if im.executable(address):
            direct.setdefault(address, []).append(evidence)
            continue
        if address & 7 or not in_data(im, address, 8, True):
            continue
        if not im.executable(unpack(im, '<Q', address)[0]):
            continue
        start = address
        while in_data(im, start - 8, 8, True) and im.executable(unpack(im, '<Q', start - 8)[0]):
            start -= 8
        if start not in tables:
            slots, cursor = [], start
            while in_data(im, cursor, 8, True):
                target = unpack(im, '<Q', cursor)[0]
                if not im.executable(target):
                    break
                slots.append(hex(target))
                cursor += 8
            tables[start] = {'address': hex(start), 'end': hex(cursor), 'slots': slots, 'references': []}
        tables[start]['references'].append(evidence)
    # Single constant function pointers count too (callbacks, one-slot tables).
    return list(tables.values()), [{'target': hex(t), 'references': refs} for t, refs in sorted(direct.items())]


# CRT entry points that are only ever reached through a table the CRT walks.
# MSVC's startup code runs the C initializers (__xi_a..__xi_z) with _initterm_e
# and the C++ dynamic initializers (__xc_a..__xc_z) with _initterm.  Those table
# slots are not referenced by any LEA (only the table bounds are), most of the
# initializers are tiny leaf thunks without .pdata, and nothing else calls them,
# so no other source here ever sees them.  The tables are found from the image:
# every direct call/jmp to an _initterm/_initterm_e import (or to a one-jmp
# thunk of it) whose RCX/RDX are set by RIP-relative LEAs just before it gives
# one [RCX, RDX) table.  TLS callbacks come from the TLS directory.  Functions
# handed to the onexit/atexit imports as a LEA'd argument are rooted as well;
# the onexit tables themselves are built at run time, so there is no static
# table to read for them.
# Many initializers are `lea ...; jmp leaf` thunks whose leaf (for example a
# two-store setter) has no .pdata and no other caller.  Those leaves are not
# rooted here: body_bundle64.py --static-tail-closure --static-call-closure
# roots every direct jmp/call destination of a lifted body that is neither a
# root nor a label, until nothing is left, so the leaves follow from these
# roots.  Without those flags they would stay unconverted.
INITTERM_IMPORTS = ('_initterm', '_initterm_e')
# import name -> argument register holding the function pointer
ONEXIT_IMPORTS = {'_crt_atexit': 'rcx', '_register_onexit_function': 'rdx',
                  '_register_thread_local_exe_atexit_callback': 'rcx'}
_RIP_MEM = re.compile(r'qword ptr \[rip ([+-]) (0x[0-9a-f]+|[0-9]+)\]$')
_LEA_RIP = re.compile(r'(r[a-z0-9]+), \[rip ([+-]) (0x[0-9a-f]+|[0-9]+)\]$')
_ARG_REGS = {'rcx': ('rcx', 'ecx', 'cx', 'cl', 'ch'), 'rdx': ('rdx', 'edx', 'dx', 'dl', 'dh')}


def _rip_target(pc, size, sign, disp):
    d = int(disp, 0)
    return pc + size + (d if sign == '+' else -d)


def harvest_crt_roots(im):
    """Return (report, [(target, source)]) for CRT-table-only entry points."""
    import capstone
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    md.skipdata = True
    iat = {}
    for dll in im.imports():
        for sym in dll['symbols']:
            if sym['name'] in INITTERM_IMPORTS or sym['name'] in ONEXIT_IMPORTS:
                iat[int(sym['iat'], 16)] = sym['name']
    # Pass 1: indirect call/jmp through those IAT slots.  A jmp is an import
    # thunk (callers use a direct call/jmp to it); a call is itself a site.
    callees = {}       # code address that behaves as the import -> import name
    sites = {}         # call/jmp pc -> import name, resolved in pass 2
    if iat:
        for lo, hi in im.code:
            for pc, size, mnemonic, operands in md.disasm_lite(im.read(lo, hi - lo), lo):
                if mnemonic not in ('call', 'jmp') or 'rip' not in operands:
                    continue
                m = _RIP_MEM.match(operands)
                if not m:
                    continue
                name = iat.get(_rip_target(pc, size, m.group(1), m.group(2)))
                if name is None:
                    continue
                if mnemonic == 'jmp':
                    callees[pc] = name
                else:
                    sites[pc] = name
    # Pass 2: the argument registers at each site, from the straight-line
    # instructions just before it (any other write to the register clears it).
    found = []         # (site pc, import name, {reg: value})
    if callees or sites:
        for lo, hi in im.code:
            window = []
            for pc, size, mnemonic, operands in md.disasm_lite(im.read(lo, hi - lo), lo):
                name = sites.get(pc)
                if name is None and mnemonic in ('call', 'jmp') and operands.startswith('0x'):
                    name = callees.get(int(operands, 16))
                if name is not None:
                    regs = {}
                    for wpc, wsize, wmn, wops in window:
                        for reg, aliases in _ARG_REGS.items():
                            if wops.split(',', 1)[0] in aliases and wmn not in ('cmp', 'test', 'push'):
                                m = _LEA_RIP.match(wops) if wmn == 'lea' else None
                                regs[reg] = _rip_target(wpc, wsize, m.group(2), m.group(3)) if m and m.group(1) == reg else None
                    found.append((pc, name, regs))
                if mnemonic.startswith('j') or mnemonic in ('call', 'ret', 'int3', 'ud2') or mnemonic.startswith('loop'):
                    window = []
                else:
                    window.append((pc, size, mnemonic, operands))
                    del window[:-8]
    roots, tables, rejected, onexit = [], [], [], []
    for pc, name, regs in found:
        if name in INITTERM_IMPORTS:
            first, last = regs.get('rcx'), regs.get('rdx')
            entry = {'site': hex(pc), 'import': name,
                     'first': hex(first) if first is not None else None,
                     'last': hex(last) if last is not None else None}
            why = None
            if first is None or last is None:
                why = 'table bounds are not both RIP-relative LEAs before the call'
            elif not first < last or (last - first) & 7 or last - first > 1 << 24:
                why = 'not an ascending qword range'
            elif not in_data(im, first, last - first):
                why = 'table is not inside one data section'
            else:
                slots = [unpack(im, '<Q', a)[0] for a in range(first, last, 8)]
                bad = [s for s in slots if s and not im.executable(s)]
                if bad:
                    why = f'non-code slot {bad[0]:#x}'
            if why:
                rejected.append(dict(entry, reason=why))
                continue
            entry.update(slots=len(slots), functions=sum(1 for s in slots if s))
            tables.append(entry)
            source = 'crt-initterm-e-table' if name == '_initterm_e' else 'crt-initterm-table'
            roots.extend((s, source) for s in slots if s)
        else:
            fn = regs.get(ONEXIT_IMPORTS[name])
            if fn is not None and im.executable(fn):
                onexit.append({'site': hex(pc), 'import': name, 'function': hex(fn)})
                roots.append((fn, 'crt-onexit-argument'))
    tls_callbacks = []
    tls = getattr(im.pe, 'DIRECTORY_ENTRY_TLS', None)
    if tls is not None and tls.struct.AddressOfCallBacks:
        cursor = tls.struct.AddressOfCallBacks
        while in_data(im, cursor, 8):
            value = unpack(im, '<Q', cursor)[0]
            if not value:
                break
            tls_callbacks.append(hex(value))
            roots.append((value, 'tls-callback'))
            cursor += 8
    report = {'import_thunks': {hex(a): n for a, n in sorted(callees.items())},
              'initterm_tables': tables, 'rejected_initterm_sites': rejected,
              'onexit_arguments': onexit, 'tls_callbacks': tls_callbacks}
    return report, roots


# Exception-handling entry points, from the UNWIND_INFO language handlers and
# their language-specific data in .xdata.  The EH runtime (eh_glue64.h) enters
# every guest funclet, filter and finally block through se_call -> dispatch and
# resumes at the continuation as a guest RIP, so each of them must be a root or
# a label.  .pdata only covers funclets that have their own unwind info: MSVC
# emits none for leaf unwind funclets (`mov rcx,[rdx+N]; jmp dtor`), which are
# the bulk of the FH3 unwind map actions.
#   __CxxFrameHandler3 and __GSHandlerCheck_EH: HandlerData starts with the
#     FuncInfo RVA (magic 0x1993052x): unwind map actions, the try blocks'
#     catch funclets, and each catch funclet's continuation (the
#     `lea rax,[rip+cont]` it returns).
#   __C_specific_handler and __GSHandlerCheck_SEH: an inline scope table;
#     filter functions, __finally funclets and __except targets.
#   __CxxFrameHandler4 / __GSHandlerCheck_EH4: compressed FuncInfo4, not
#     decoded here; such sites are counted in the report, never guessed.
# A statically linked GS handler is classified by the import thunk it calls.
FH3_MAGICS = (0x19930520, 0x19930521, 0x19930522)
EH_THUNK_KINDS = {'__CxxFrameHandler3': 'fh3', '__C_specific_handler': 'seh', '__CxxFrameHandler4': 'fh4'}
SETJMP_IMPORTS = ('__intrinsic_setjmp', '__intrinsic_setjmpex', '_setjmp', '_setjmpex')


def _iat_names(im):
    return {int(sym['iat'], 16): sym['name'] for dll in im.imports() for sym in dll['symbols']}


def _thunk_import(im, iat, pc):
    """Import name if pc is a `jmp qword ptr [rip+IAT]` thunk."""
    try:
        ins = im.decode(pc)
    except ValueError:
        return None
    m = _RIP_MEM.match(ins.op_str) if ins.mnemonic == 'jmp' else None
    return iat.get(_rip_target(pc, ins.size, m.group(1), m.group(2))) if m else None


def _handler_layout(im, iat, handler):
    name = _thunk_import(im, iat, handler)
    if name is not None:
        return EH_THUNK_KINDS.get(name), name
    # Static __GSHandlerCheck_*: the first direct call/jmp to a handler thunk
    # in its body gives the layout; plain __GSHandlerCheck has no such call.
    pc = handler
    for _ in range(64):
        try:
            ins = im.decode(pc)
        except ValueError:
            break
        if ins.mnemonic in ('call', 'jmp') and ins.op_str.startswith('0x'):
            kind = EH_THUNK_KINDS.get(_thunk_import(im, iat, int(ins.op_str, 16)))
            if kind:
                return kind, f'static (calls {kind})'
        if ins.mnemonic in ('ret', 'int3'):
            break
        pc += ins.size
    return None, 'static (no language data)'


def harvest_eh_roots(im):
    """Return (report, [(target, source)]) for EH funclets, filters and continuations."""
    iat = _iat_names(im)
    ends = {s: e for s, e, _ in im.unwind_ranges()}
    layouts, roots = {}, []
    counts = {'fh3_funcinfo': 0, 'bad_funcinfo': 0, 'seh_scope_tables': 0, 'fh4_unsupported': 0}
    seen_funcinfo = set()
    for begin, end, info in im.unwind_ranges():
        if not in_data(im, info, 4, True):
            continue
        ver_flags, _, ncodes, _ = im.read(info, 4)
        flags = ver_flags >> 3
        if flags & 4 or not flags & 3:          # chained, or no handler
            continue
        slot = info + 4 + 2 * ((ncodes + 1) & ~1)
        if not in_data(im, slot, 8, True):
            continue
        handler = im.base + unpack(im, '<I', slot)[0]
        data = slot + 4
        if handler not in layouts:
            layouts[handler] = _handler_layout(im, iat, handler)
            roots.append((handler, 'eh-language-handler'))
        kind = layouts[handler][0]
        if kind == 'fh4':
            counts['fh4_unsupported'] += 1
        elif kind == 'fh3':
            funcinfo = im.base + unpack(im, '<I', data)[0]
            if funcinfo in seen_funcinfo:
                continue
            seen_funcinfo.add(funcinfo)
            if not in_data(im, funcinfo, 40, True) or unpack(im, '<I', funcinfo)[0] & 0x1fffffff not in FH3_MAGICS:
                counts['bad_funcinfo'] += 1
                continue
            counts['fh3_funcinfo'] += 1
            max_state, unwind_map, ntry, try_map = unpack(im, '<iiIi', funcinfo + 4)
            if unwind_map and 0 < max_state < 1 << 16 and in_data(im, im.base + unwind_map, 8 * max_state, True):
                for k in range(max_state):
                    action = unpack(im, '<i', im.base + unwind_map + 8 * k + 4)[0]
                    if action:
                        roots.append((im.base + action, 'cxx-unwind-funclet'))
            if not try_map or not 0 < ntry < 1 << 16 or not in_data(im, im.base + try_map, 20 * ntry, True):
                continue
            for t in range(ntry):
                ncatch, handlers = unpack(im, '<Ii', im.base + try_map + 20 * t + 12)
                if not 0 < ncatch < 1 << 12 or not in_data(im, im.base + handlers, 20 * ncatch, True):
                    continue
                for c in range(ncatch):
                    disp = unpack(im, '<i', im.base + handlers + 20 * c + 12)[0]
                    if not disp:
                        continue
                    funclet = im.base + disp
                    roots.append((funclet, 'cxx-catch-funclet'))
                    # The catch funclet returns its continuation in RAX.
                    pc, stop = funclet, ends.get(funclet, funclet + 0x400)
                    while pc < stop:
                        try:
                            ins = im.decode(pc)
                        except ValueError:
                            break
                        if ins.mnemonic == 'lea':
                            m = _LEA_RIP.match(ins.op_str)
                            if m and m.group(1) == 'rax':
                                target = _rip_target(pc, ins.size, m.group(2), m.group(3))
                                if im.executable(target):
                                    roots.append((target, 'cxx-catch-continuation'))
                        pc += ins.size
        elif kind == 'seh':
            if not in_data(im, data, 4, True):
                continue
            count = unpack(im, '<I', data)[0]
            if not 0 < count < 1 << 12 or not in_data(im, data + 4, 16 * count, True):
                continue
            counts['seh_scope_tables'] += 1
            for k in range(count):
                _, _, handler_rva, jump_rva = unpack(im, '<4I', data + 4 + 16 * k)
                if jump_rva:
                    if handler_rva > 1:      # 1 = EXCEPTION_EXECUTE_HANDLER, no filter
                        roots.append((im.base + handler_rva, 'seh-filter'))
                    roots.append((im.base + jump_rva, 'seh-except-target'))
                elif handler_rva:
                    roots.append((im.base + handler_rva, 'seh-finally'))
    report = dict(counts, language_handlers={hex(h): {'layout': k, 'name': n} for h, (k, n) in sorted(layouts.items())},
                  roots_by_source={s: len({t for t, src in roots if src == s}) for s in
                                   ('eh-language-handler', 'cxx-unwind-funclet', 'cxx-catch-funclet',
                                    'cxx-catch-continuation', 'seh-filter', 'seh-finally', 'seh-except-target')})
    return report, roots


def harvest_reloc_roots(im):
    """Every absolute (DIR64 base-relocated) pointer whose value is code.

    The loader relocates every absolute address in the image, so this is the
    complete set of statically initialised code pointers, wherever they sit:
    vtables, CRT tables, and structs such as the .data getter/setter and
    name/function records that code reaches only through the struct's base,
    which harvest_pointer_tables (contiguous code-pointer runs from a
    referenced address) cannot see.  Candidates still pass the validator.
    """
    roots, counts = [], {'data': 0, 'code': 0}
    for block in getattr(im.pe, 'DIRECTORY_ENTRY_BASERELOC', []):
        for entry in block.entries:
            if entry.type != 10:                # IMAGE_REL_BASED_DIR64
                continue
            slot = im.base + entry.rva
            value = unpack(im, '<Q', slot)[0]
            if not im.executable(value):
                continue
            where = 'code' if im.executable(slot) else 'data'
            counts[where] += 1
            roots.append((value, 'reloc-code-pointer-in-text' if where == 'code' else 'reloc-data-code-pointer'))
    return counts, roots


def harvest_setjmp_returns(im):
    """The instruction after each setjmp call: longjmp resumes there as a guest RIP.

    A byte scan, not a disassembly: `jmp [rip+IAT]` thunks (FF 25) and the
    calls to them (E8 rel32) or to the IAT slot (FF 15), each confirmed by
    decoding it.  A hit inside another instruction can only add a candidate,
    and the validator still checks the return address.
    """
    iat = {a for a, n in _iat_names(im).items() if n in SETJMP_IMPORTS}
    roots = []
    if not iat:
        return roots
    def hits(pattern, size):
        for lo, hi in im.code:
            data = im.read(lo, hi - lo)
            for m in re.finditer(pattern, data, re.S):
                pc = lo + m.start()
                if pc + size <= hi:
                    yield pc, pc + size + struct.unpack_from('<i', data, m.start() + size - 4)[0]
    def decoded(pc, mnemonic):
        try:
            return im.decode(pc).mnemonic == mnemonic
        except ValueError:
            return False
    thunks = {pc for pc, t in hits(b'\xff\x25', 6) if t in iat and decoded(pc, 'jmp')}
    for pc, t in hits(b'\xff\x15', 6):
        if t in iat and decoded(pc, 'call'):
            roots.append((pc + 6, 'setjmp-return'))
    if thunks:
        for pc, t in hits(b'\xe8', 5):
            if t in thunks and decoded(pc, 'call'):
                roots.append((pc + 5, 'setjmp-return'))
    return roots


_SWITCH_LOAD = re.compile(r'(e[a-z]+|r[0-9]+d), dword ptr \[(r[a-z0-9]+) \+ (r[a-z0-9]+)\*4 \+ (0x[0-9a-f]+)\]$')


def harvest_switch_roots(im, references, configured_sites):
    """Case targets of MSVC switches the local-indirect config does not hold.

    MSVC x64 switch: `lea rB,[rip->__ImageBase]` ... `mov r32,[rB+rI*4+T]`
    `add r,rB` `jmp r`, T the RVA of a table of case RVAs (in .text, after the
    function; .pdata covers it, so it shows as a chained fragment).  A site
    in the config is lowered inside its body; any other `jmp reg` goes
    through dispatch, so each case must be a root.  Some switches have no
    bound check (`__assume`), so the table is read while the entries stay
    inside the function's contiguous .pdata run and the next entry is not
    another switch's table; the validator checks each case.
    """
    ranges = sorted((s, e) for s, e, _ in im.unwind_ranges())
    starts = [s for s, _ in ranges]
    bases = sorted({pc for pc, target, kind in references if kind == 'lea-rip' and target == im.base})
    sites, tables = [], set()
    for pc in bases:
        loads, cur = {}, pc
        for _ in range(30):
            try:
                ins = im.decode(cur)
            except ValueError:
                break
            m = _SWITCH_LOAD.match(ins.op_str) if ins.mnemonic == 'mov' else None
            if m:
                loads[m.group(1)] = int(m.group(4), 16)
            if ins.mnemonic == 'jmp' and not ins.op_str.startswith('0x') and '[' not in ins.op_str:
                if loads:
                    sites.append((cur, im.base + list(loads.values())[-1]))
                    tables.add(im.base + list(loads.values())[-1])
                break
            if ins.mnemonic in ('ret', 'int3') or (ins.mnemonic == 'jmp' and ins.op_str.startswith('0x')):
                break
            cur += ins.size
    roots, counts = [], {'switch_sites': 0, 'configured': 0, 'unconfigured': 0, 'cases': 0}
    for site, table in sorted(set(sites)):
        counts['switch_sites'] += 1
        if site in configured_sites:
            counts['configured'] += 1
            continue
        k = bisect.bisect_right(starts, site) - 1
        if k < 0 or not ranges[k][0] <= site < ranges[k][1]:
            continue
        lo, hi, j = ranges[k][0], ranges[k][1], k
        while j > 0 and ranges[j - 1][1] == lo:
            j -= 1
            lo = ranges[j][0]
        while k + 1 < len(ranges) and ranges[k + 1][0] == hi:
            k += 1
            hi = ranges[k][1]
        counts['unconfigured'] += 1
        for n in range(1024):
            slot = table + 4 * n
            if n and slot in tables:
                break
            target = im.base + unpack(im, '<I', slot)[0]
            if not lo <= target < hi:
                break
            roots.append((target, 'switch-case'))
            counts['cases'] += 1
    return counts, roots


def merge_config(config, targets, image_sha):
    """Empty root maps admit bodies without inventing local jump/call edges."""
    if config.get('image_sha256', image_sha) != image_sha:
        raise ValueError('local-indirect config image pin mismatch')
    result = dict(config)
    functions = {hex(int(a, 16)): dict(jumps) for a, jumps in config.get('functions', {}).items()}
    for target in sorted(targets):
        functions.setdefault(hex(target), {})
    result['functions'] = dict(sorted(functions.items(), key=lambda kv: int(kv[0], 16)))
    result['image_sha256'] = image_sha
    metadata = dict(config.get('vtarget_harvest', {}))
    metadata.update(format=1, roots_only=True, count=len(targets), static_candidates_NOT_execution=True)
    result['vtarget_harvest'] = metadata
    return result



def bundle_label_coverage(path, manifest, wanted):
    """Stream either exact label-index layout with manifest identity checks."""
    from bundle_label_index64 import scan_label_table64
    return scan_label_table64(path, manifest['entries'], wanted)


def site_report(path, vtables, accepted):
    by_slot = {}
    for table in vtables:
        for index, raw in enumerate(table['slots']):
            t = int(raw, 16)
            if t in accepted:
                by_slot.setdefault(index * 8, set()).add(t)
    result = []
    with open(path, newline='') as f:
        for row in csv.DictReader(f, delimiter='\t'):
            if row.get('resolved_target'):
                continue
            hint = row.get('hint', '')
            # Existing audit uses mem+0xNN, with a separate kind for registers.
            m = re.fullmatch(r'mem\+(0x[0-9a-fA-F]+|[0-9]+)', hint)
            slot = int(m.group(1), 0) if m else None
            targets = by_slot.get(slot, set())
            result.append(dict(row, vtable_slot=hex(slot) if slot is not None else None,
                               candidate_targets=[hex(t) for t in sorted(targets)],
                               status='vtable-slot-candidates' if targets else 'unknown',
                               resolved=False,
                               reason='dynamic receiver/type is unproved; slot matches do not resolve the call'))
    return result


_VERIFY = {}

def verify_target(target):
    from body_bundle64 import lift_target
    ctx = _VERIFY
    try:
        fn = lift_target(ctx['image'], target, ctx['jumps'].get(target), ctx['unwind'], ctx['chain'])
        body = fn.emit(multi_entry=True)
        return {'target': hex(target), 'clean': not fn.untranslated,
                'instructions': len(fn.instructions), 'body_sha256': hashlib.sha256(body.encode()).hexdigest(),
                'untranslated': {hex(pc): reason for pc, reason in fn.untranslated.items()}}
    except Exception as e:
        return {'target': hex(target), 'clean': False, 'error': str(e)}


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--image', required=True)
    p.add_argument('--output', required=True, help='private output directory')
    p.add_argument('--local-indirect-targets', help='existing jumptable config, preserved verbatim inside functions')
    p.add_argument('--prior-bundle-manifest')
    p.add_argument('--prior-bundle-table', help='exact generated bundle_table.c; omit already dispatchable roots')
    p.add_argument('--indirect-sites', help='helgengaps indirect_calls.tsv')
    p.add_argument('--verify-lifts', choices=('new', 'non-pdata', 'all'))
    p.add_argument('--jobs', type=int, default=1)
    p.add_argument('--extra-roots', action='append', default=[], choices=('eh', 'reloc', 'setjmp', 'switch', 'all'),
                   help='opt-in roots for builds with no JIT (iOS): EH funclets, filters and continuations, '
                        'every relocated code pointer, setjmp returns, unconfigured switch cases')
    a = p.parse_args(argv)
    if a.jobs < 1:
        p.error('--jobs must be positive')
    if a.prior_bundle_table and not a.prior_bundle_manifest:
        p.error('--prior-bundle-table requires --prior-bundle-manifest')
    from pe64 import Image
    from body_bundle64 import indirect_validator_for, chain_limit_for, validate_harvest_config
    im = Image(a.image)
    if im.sha256 != MAIN_SHA:
        raise ValueError('pinned SkyrimSE.exe SHA-256 mismatch')
    out = Path(a.output)
    out.mkdir(parents=True, exist_ok=True)
    def write(name, data):
        (out / name).write_text(json.dumps(data, indent=2) + '\n')
    vtables = harvest_vtables(im)
    write('vtables.json', vtables)
    extra = {'eh', 'reloc', 'setjmp', 'switch'} if 'all' in a.extra_roots else set(a.extra_roots)
    references = list(code_references(im))
    tables, direct = harvest_pointer_tables(im, references)
    write('pointer-tables.json', {'tables': tables, 'direct_code_references': direct})
    roots = {}
    def add(target, source):
        roots.setdefault(target, set()).add(source)
    for t in vtables:
        for raw in t['slots']:
            add(int(raw, 16), 'rtti-vtable')
    for t in tables:
        for raw in t['slots']:
            add(int(raw, 16), 'referenced-pointer-table')
    for t in direct:
        add(int(t['target'], 16), 'code-address-reference')
    # CRT initializer tables, onexit arguments and TLS callbacks (see harvest_crt_roots).
    crt, crt_roots = harvest_crt_roots(im)
    write('crt-tables.json', crt)
    for target, source in crt_roots:
        add(target, source)
    # Opt-in (--extra-roots), for builds with no JIT to catch misses: EH
    # funclets/filters/continuations, every relocated code pointer, setjmp
    # returns, unconfigured switch cases.  Off by default, so the Android and
    # Linux outputs stay as they were unless asked.
    eh, reloc_counts, switch_counts = {}, {}, {}
    if 'eh' in extra:
        eh, eh_roots = harvest_eh_roots(im)
        write('eh-roots.json', eh)
        for target, source in eh_roots:
            add(target, source)
    if 'reloc' in extra:
        reloc_counts, reloc_roots = harvest_reloc_roots(im)
        for target, source in reloc_roots:
            add(target, source)
    if 'setjmp' in extra:
        for target, source in harvest_setjmp_returns(im):
            add(target, source)
    if 'switch' in extra:
        cfg = json.loads(Path(a.local_indirect_targets).read_text()) if a.local_indirect_targets else {}
        configured = {int(site, 16) for sites in cfg.get('functions', {}).values() for site in sites}
        switch_counts, switch_roots = harvest_switch_roots(im, references, configured)
        write('switch-roots.json', {'counts': switch_counts, 'cases': sorted({hex(t) for t, _ in switch_roots})})
        for target, source in switch_roots:
            add(target, source)
    pdata = {start for start, _, _ in im.unwind_ranges()}
    for t in pdata:
        add(t, 'pdata')
    ends = {s: e for s, e, _ in im.unwind_ranges()}
    unwind = ends, sorted(ends)
    validator = indirect_validator_for(im, unwind)
    from chained_table_data64 import chained_table_ranges, data_reason
    table_data = chained_table_ranges(im)
    write('chained-table-data.json', table_data)
    accepted, rejected = set(), []
    for t in sorted(roots):
        why = data_reason(t, table_data)
        if why is None:
            why = validator(t) if t not in pdata else None
        if not im.executable(t):
            why = 'not executable in pinned image'
        if why is None:
            accepted.add(t)
        else:
            rejected.append({'target': hex(t), 'sources': sorted(roots[t]), 'reason': why})
    write('rejected.json', rejected)
    config = json.loads(Path(a.local_indirect_targets).read_text()) if a.local_indirect_targets else {}
    validate_harvest_config(config, a.prior_bundle_manifest)
    conflicts = [{'target': raw, 'reason': why}
                 for raw in config.get('functions', {})
                 if (why := data_reason(int(raw, 16), table_data)) is not None]
    if conflicts:
        write('input-data-root-conflicts.json', conflicts)
        raise ValueError('existing local-indirect config contains proven table-data roots; '
                         'input is unchanged; correct those roots explicitly before harvesting')
    write('roots.json', [{'target': hex(t), 'sources': sorted(roots[t])} for t in sorted(accepted)])
    prior = set()
    previous = None
    if a.prior_bundle_manifest:
        previous = json.loads(Path(a.prior_bundle_manifest).read_text())
        if previous.get('main_image_sha256') != im.sha256:
            raise ValueError('prior bundle image pin mismatch')
        prior = {int(row['target'], 16) for row in previous['entries']}
    prior_labels = set(prior)
    coverage = None
    if a.prior_bundle_table:
        prior_labels, coverage = bundle_label_coverage(a.prior_bundle_table, previous, accepted)
    new = accepted - prior_labels
    # With a verified prior table, omit every already-dispatchable fragment.
    # Without it retain all discovered roots (including manifest roots) so the
    # output remains usable without assuming any particular previous bundle.
    emitted = new if a.prior_bundle_table else accepted
    merged = merge_config(config, emitted, im.sha256)
    if a.prior_bundle_table:
        merged['vtarget_harvest']['required_prior_manifest_sha256'] = hashlib.sha256(Path(a.prior_bundle_manifest).read_bytes()).hexdigest()
        merged['vtarget_harvest']['prior_table'] = coverage
    write('local-indirect-targets.json', merged)
    write('new-roots.json', [hex(t) for t in sorted(new)])
    report = {'image_sha256': im.sha256, 'vtables': len(vtables),
              'vtable_slots': sum(len(t['slots']) for t in vtables),
              'pointer_tables': len(tables), 'direct_code_references': len(direct),
              'pdata_starts': len(pdata), 'accepted_roots': len(accepted), 'rejected_roots': len(rejected),
              'roots_by_source': {s: sum(s in kinds for t, kinds in roots.items() if t in accepted)
                                  for s in ('rtti-vtable', 'referenced-pointer-table', 'code-address-reference', 'pdata',
                                            'crt-initterm-table', 'crt-initterm-e-table', 'crt-onexit-argument',
                                            'tls-callback', 'eh-language-handler', 'cxx-unwind-funclet',
                                            'cxx-catch-funclet', 'cxx-catch-continuation', 'seh-filter', 'seh-finally',
                                            'seh-except-target', 'reloc-data-code-pointer', 'reloc-code-pointer-in-text',
                                            'setjmp-return', 'switch-case')},
              'extra_roots': sorted(extra),
              'eh': {k: v for k, v in eh.items() if k != 'language_handlers'},
              'relocated_code_pointers': reloc_counts,
              'switch_roots': switch_counts,
              'crt_initterm_tables': len(crt['initterm_tables']),
              'crt_rejected_initterm_sites': len(crt['rejected_initterm_sites']),
              'prior_manifest_roots': len(prior), 'new_roots_not_in_prior_manifest': len(accepted - prior),
              'already_dispatchable': len(accepted & prior_labels),
              'new_body_roots': len(new), 'emitted_harvest_roots': len(emitted),
              'prior_table': coverage,
              'new_body_roots_basis': 'exact prior roots + labels' if a.prior_bundle_table else 'prior manifest roots only',
              'execution_coverage': False, 'changes_lift_semantics': False,
              'chained_table_data_proofs': len(table_data)}
    if a.indirect_sites:
        sites = site_report(a.indirect_sites, vtables, accepted)
        write('indirect-sites.json', sites)
        report['indirect_sites'] = {'total': len(sites), 'resolved': 0,
                                  'with_vtable_slot_candidates': sum(bool(s['candidate_targets']) for s in sites),
                                  'without_vtable_slot_candidates': sum(not s['candidate_targets'] for s in sites),
                                  'still_unknown_dynamic_receiver': len(sites)}
    write('report.json', report)
    print(json.dumps(report), flush=True)
    if a.verify_lifts:
        todo = new if a.verify_lifts == 'new' else accepted - pdata if a.verify_lifts == 'non-pdata' else accepted
        jumps = {int(fn, 16): {int(pc, 16): [int(t, 16) for t in ts] for pc, ts in js.items()}
                 for fn, js in merged['functions'].items() if js}
        _VERIFY.update(image=im, unwind=unwind, chain=chain_limit_for(im, unwind), jumps=jumps)
        counts = {'targets': len(todo), 'clean': 0, 'failures': 0}
        failures = []
        with (out / 'lift-check.jsonl').open('w') as f:
            def consume(rows):
                for row in rows:
                    f.write(json.dumps(row) + '\n')
                    counts['clean' if row['clean'] else 'failures'] += 1
                    if not row['clean']:
                        failures.append(row)
                    if (counts['clean'] + counts['failures']) % 1000 == 0:
                        f.flush()
                        print(json.dumps({'lift_progress': counts}), flush=True)
            if a.jobs == 1:
                consume(map(verify_target, sorted(todo)))
            else:
                with multiprocessing.get_context('fork').Pool(a.jobs) as pool:
                    consume(pool.imap(verify_target, sorted(todo), chunksize=16))
        report['lift_verification'] = counts
        write('lift-failures.json', failures)
        # A second ready-to-use config removes only newly contributed roots
        # proven unclean. Every excluded root stays in the failure ledger.
        # Existing jump declarations and previous bundle entries are untouched.
        blocked = {int(row['target'], 16) for row in failures}
        clean_config = merge_config(config, emitted - blocked, im.sha256)
        clean_config['vtarget_harvest'].update(merged['vtarget_harvest'])
        clean_config['vtarget_harvest']['count'] = len(emitted - blocked)
        clean_config['vtarget_harvest']['excluded_unclean_roots'] = [hex(t) for t in sorted(emitted & blocked)]
        write('local-indirect-targets-clean.json', clean_config)
        report['clean_emitted_harvest_roots'] = len(emitted - blocked)
        report['excluded_unclean_roots'] = len(emitted & blocked)
        write('report.json', report)
        print(json.dumps({'lift_verification': counts}), flush=True)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
