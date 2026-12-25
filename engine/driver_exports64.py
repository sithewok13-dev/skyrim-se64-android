#!/usr/bin/env python3
"""Driver ABI shared by HOST JIT/AOT bodies, remote recipes and Android links.

Generated guest se_f_* implementations must remain local to each owner. x87
SoftFloat is linked privately into bodies (body_softfloat_link64.py), not supplied
by the driver. Optional weak identities enable optimizations only when compiled.
"""
from __future__ import annotations
import argparse
import ast
import json
from pathlib import Path
import re
import subprocess

# One source of truth. GNU ld and Android lld both accept these exact flags.
REQUIRED = ('se_fp_scalar', 'se_fp_sqrt64', 'se_native_sdl_pump_events')
OPTIONAL = ('se_execution_guest_call_dispatch64', 'se_execution_safepoint_dispatch64', 'se_region_index64', 'se_mem_epoch64', 'se_execution_pause_dispatch64', 'se_identity_active64', 'se_identity_native_load64', 'se_identity_native_store64', 'se_identity_indices64', 'se_identity_binding64', 'se_identity_scalar_load1_64', 'se_identity_scalar_load2_64', 'se_identity_scalar_load4_64', 'se_identity_scalar_load8_64', 'se_identity_scalar_store1_64', 'se_identity_scalar_store2_64', 'se_identity_scalar_store4_64', 'se_identity_scalar_store8_64', 'se_hw_fast64', 'se_hw_hook64', 'se_hw_register_ex64',
                 'se64_direct_last64', 'se64_direct_gate64')


def link_flags64():
    return ['-Wl,--export-dynamic-symbol='+name for name in REQUIRED+OPTIONAL]


# Added (iOS): ld64 has no --export-dynamic-symbol. The iOS driver is a
# dylib (the app's SE64Driver framework) whose exports are an
# -exported_symbols_list: these names in Mach-O spelling, plus the app
# entry's two. A body framework links against it for the same ABI.
APPLE_ENTRY = ('se64_driver_main', 'se_native_sdl_ios_adopt_window')
# Added (iOS): perfstats64.h's weak Present hook, which the app's touch overlay
# sets through dlsym for its FPS readout; listed only when the objects define it.
APPLE_OPTIONAL = ('se64_ios_present_hook',)


def apple_exports64(defined=None):
    """Mach-O export list; OPTIONAL names only when `defined` (a set of
    Mach-O names in the objects) holds them. REQUIRED and APPLE_ENTRY always."""
    names = []
    for name in REQUIRED+APPLE_ENTRY+OPTIONAL+APPLE_OPTIONAL:
        mach = '_'+name
        if name in APPLE_OPTIONAL and (defined is None or mach not in defined):
            continue
        if name in OPTIONAL and defined is not None and mach not in defined:
            continue
        names.append(mach)
    return names


def host_recipe64(script):
    """Generate a self-contained HOST recipe from this ABI (also for remotes).

    Literal generated flags let the supervisor recipe remain usable before a
    worker merge. Remote staging regenerates the block from its own checkout.
    """
    begin, end = '# BEGIN generated driver_exports64.py', '# END generated driver_exports64.py'
    if begin in script:
        if script.count(begin) != 1 or script.count(end) != 1:
            raise ValueError('ambiguous generated HOST export block')
        a, b = script.index(begin), script.index(end)+len(end)
        block = script[a:b]
        links = [line for line in block.splitlines() if line.startswith('gcc $driver_flags child-locale-driver.o')]
        if len(links) != 1:
            raise ValueError('missing generated HOST link')
        script = script[:a]+links[0]+script[b:]
    marker = 'gcc $driver_flags child-locale-driver.o'
    if script.count(marker) != 1:
        raise ValueError('unrecognized HOST driver link recipe')
    lines = script.splitlines()
    index = next(i for i, line in enumerate(lines) if line.startswith(marker))
    if len(re.findall(r'(?:^|\s)-o\s+child-local-driver(?:\s|$)', lines[index])) != 1:
        raise ValueError('unrecognized HOST driver output')
    link = re.sub(r' -Wl,--export-dynamic-symbol=se_\w+', '', lines[index]).replace(' $runtime_exports', '')
    if ' -Wl,--export-dynamic' in link:
        raise ValueError('broad HOST export would expose single-entry guest bodies')
    link = link.replace(marker, marker+' $runtime_exports', 1)
    block = [begin, "runtime_exports='"+' '.join(link_flags64())+"'", link,
             'nm -D --defined-only child-local-driver > driver-runtime-exports.txt',
             'for symbol in '+' '.join(REQUIRED)+'; do',
             "  awk -v symbol=\"$symbol\" '$NF == symbol {found=1} END {exit !found}' driver-runtime-exports.txt || exit 2",
             'done',
             "if grep -Eq '[[:space:]]se_f_[[:alnum:]_]+$' driver-runtime-exports.txt; then exit 2; fi", end]
    lines[index:index+1] = block
    return '\n'.join(lines)+'\n'


def symbols64(path, nm='nm', dynamic=True, defined=True):
    cmd = [nm] + (['-D'] if dynamic else []) + (['--defined-only'] if defined else ['--undefined-only']) + [str(path)]
    result = subprocess.run(cmd, check=True, text=True, capture_output=True)
    symbols = {}
    for line in result.stdout.splitlines():
        fields = line.split()
        if len(fields) >= 2:
            symbols[fields[-1].split('@')[0]] = fields[-2]
    return symbols


def audit_source64(root):
    """Audit non-static se_* declarations in all body-emittable headers.

    Includes are followed transitively; extension HEADERS are read as Python AST
    data without importing the lifter or needing original game/decode packages.
    The ELF audit separately checks actual compiler-produced body references.
    """
    root = Path(root)
    pending = ['body_abi64.h']
    emitted_strings = []
    for path in [root/'lift.py', *sorted(root.glob('lift_ext_*.py'))]:
        if not path.is_file():
            continue
        tree = ast.parse(path.read_text())
        emitted_strings.extend(node.value for node in ast.walk(tree) if isinstance(node, ast.Constant) and isinstance(node.value, str))
        for node in ast.walk(tree):
            if isinstance(node, ast.Assign) and any(isinstance(t, ast.Name) and t.id == 'HEADERS' for t in node.targets):
                pending.extend(ast.literal_eval(node.value))
    seen, declarations = set(), set()
    while pending:
        name = pending.pop()
        if name in seen:
            continue
        seen.add(name)
        text = (root/name).read_text()
        text = re.sub(r'/\*.*?\*/|//[^\n]*', '', text, flags=re.S)
        pending.extend(h for h in re.findall(r'^\s*#include\s+"([^"]+)"', text, re.M) if (root/h).is_file())
        # Body headers declare their external helpers with ordinary C
        # prototypes. Anchoring at a declaration type excludes inline calls;
        # the independent ELF audit covers actual emitted references too.
        declarations.update(re.findall(
            r'^\s*(?:extern\s+)?(?:int|void|size_t|u?int\w*_t|Se\w+)\s+\**(se_\w+)\s*\([^;{}]*\)\s*(?:__attribute__\s*\(\(.*?\)\))?\s*;',
            text, re.M))
        # The optional default-visible weak TLS pointer is a definition.
        if re.search(r'\b__thread\s+SeRegionIndex64\s*\*se_region_index64\s*;', text):
            declarations.add('se_region_index64')
    # Emitted explicit extern declarations need the same ABI even if a future
    # extension puts them directly into its C text rather than a header.
    for text in emitted_strings:
        declarations.update(re.findall(r'\bextern\s+[\w\s*]+?\b(se_\w+)\s*\(', text))
    unexpected = declarations - set(REQUIRED+OPTIONAL)
    if unexpected:
        raise ValueError('body header declarations missing from driver export ABI: '+', '.join(sorted(unexpected)))
    for required in ('se_fp_scalar', 'se_fp_sqrt64'):
        if required not in declarations:
            raise ValueError('body header audit did not discover '+required)
    return {'headers': sorted(seen), 'external_se_symbols': sorted(declarations)}


# Weak diagnostic switches read by region-site/epoch bodies (region_sites64.h). A body may only
# reference them as weak undefined (absent = default epoch-window mode); the driver never exports them.
WEAK_BODY_ONLY = ('se_region_sites_mode64', 'se_region_epoch_verify64', 'se_region_hoist_mode64', 'se_region_persist_mode64')


def check_exports64(driver, bodies=(), nm='nm'):
    exported = symbols64(driver, nm)
    defined = symbols64(driver, nm, dynamic=False)
    missing = set(REQUIRED) - exported.keys()
    missing.update(s for s in OPTIONAL if s in defined and s not in exported)
    forbidden = sorted(s for s in exported if s.startswith('se_f_'))
    audits = []
    for body in bodies:
        imports = symbols64(body, nm, defined=False)
        dependencies = sorted(s for s in imports if s.startswith('se_'))
        unknown = set(dependencies) - set(REQUIRED+OPTIONAL+WEAK_BODY_ONLY)
        strong = sorted(s for s in dependencies if s in WEAK_BODY_ONLY and imports[s] not in ('w','v'))
        if strong:
            raise ValueError('weak-only body diagnostic referenced strongly: '+', '.join(strong))
        if unknown:
            raise ValueError('unlisted body dependency: '+', '.join(sorted(unknown)))
        # Undefined weak optimization identities may legitimately remain absent.
        missing.update(s for s in dependencies if imports[s] not in ('w','v') and s not in exported)
        softfloat = sorted(s for s in imports if s.startswith(('softfloat_', 'extF80_', 'f32_to_extF80', 'f64_to_extF80', 'i64_to_extF80')))
        if softfloat:
            raise ValueError('x87 body must privately link SoftFloat: '+', '.join(softfloat))
        audits.append({'body': str(body), 'driver_dependencies': dependencies})
    if missing or forbidden:
        raise ValueError(f'driver export ABI mismatch: missing={sorted(missing)} forbidden_guest_exports={forbidden[:8]}')
    return {'pass': True, 'required': list(REQUIRED), 'optional_present': sorted(set(OPTIONAL)&exported.keys()), 'bodies': audits}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('command', choices=('flags','apple-exports','check','audit-source','host-recipe','check-host-recipe'))
    p.add_argument('--driver', type=Path)
    p.add_argument('--recipe', type=Path)
    p.add_argument('--body', action='append', default=[], type=Path)
    p.add_argument('--nm', default='nm')
    p.add_argument('--defined', type=Path, help='apple-exports: file of defined Mach-O names (nm -gU)')
    p.add_argument('--source', type=Path, default=Path(__file__).resolve().parent)
    a = p.parse_args()
    if a.command == 'flags':
        print(' '.join(link_flags64()))
    elif a.command == 'apple-exports':
        defined = None
        if a.defined:
            defined = {line.split()[-1] for line in a.defined.read_text().splitlines() if line.split()}
        print('\n'.join(apple_exports64(defined)))
    elif a.command in ('host-recipe', 'check-host-recipe'):
        if not a.recipe:
            p.error('host-recipe requires --recipe')
        original = a.recipe.read_text()
        generated = host_recipe64(original)
        if a.command == 'check-host-recipe':
            if original != generated:
                raise ValueError('stale HOST export block; regenerate with host-recipe')
            print('HOST export recipe matches driver_exports64.py')
        else:
            print(generated, end='')
    elif a.command == 'audit-source':
        print(json.dumps(audit_source64(a.source), sort_keys=True))
    else:
        if not a.driver:
            p.error('check requires --driver')
        print(json.dumps(check_exports64(a.driver, a.body, a.nm), sort_keys=True))

if __name__ == '__main__':
    main()
