#!/usr/bin/env python3
"""Joins the oracle's parts into the cases file the app reads, sorted by
address (a function's cases stay together), with its header:
"SE64ST2\\0", a u32 count, then 24-byte cases.

  merge_cases.py OUT.bin PART.bin...
  merge_cases.py --summary PART.sum...   (one line adding up the parts)"""
import re, struct, sys

if sys.argv[1] == '--summary':
    keys = ['functions', 'cases kept', 'inputs the PC code itself can\'t run', 'too long', 'stop in the converted code', 'differ']
    tot = dict.fromkeys(keys, 0)
    fns_kept = 0
    for p in sys.argv[2:]:
        s = open(p).read()
        for k in keys:
            m = re.search(r'(\d+) ' + re.escape(k), s)
            if m: tot[k] += int(m.group(1))
        m = re.search(r'kept \((\d+) functions\)', s)
        if m: fns_kept += int(m.group(1))
    line = ('%d functions, %d cases kept (%d functions), %d inputs the PC code itself can\'t run, %d too long, %d stop in the converted code, %d differ'
            % (tot['functions'], tot['cases kept'], fns_kept, tot["inputs the PC code itself can't run"], tot['too long'], tot['stop in the converted code'], tot['differ']))
    # The rsqrt/rcp counts: only oracles built with the switch (build_oracle.sh APPROX=1) print them.
    ap, seen = [0, 0, 0], False
    for p in sys.argv[2:]:
        m = re.search(r'(\d+) kept use rsqrt/rcp \((\d+) with other bits than this CPU\), (\d+) rsqrt/rcp left out', open(p).read())
        if m:
            seen = True
            ap = [a + int(b) for a, b in zip(ap, m.groups())]
    if seen:
        line += ', %d kept use rsqrt/rcp (%d with other bits than this CPU), %d rsqrt/rcp left out' % tuple(ap)
    print(line)
    sys.exit(0)
recs = []
for p in sys.argv[2:]:
    b = open(p, 'rb').read()
    assert len(b) % 24 == 0, p
    recs += [b[i:i + 24] for i in range(0, len(b), 24)]
recs.sort(key=lambda r: struct.unpack_from('<QI', r))
with open(sys.argv[1], 'wb') as f:
    f.write(b'SE64ST2\0' + struct.pack('<I', len(recs)))
    f.writelines(recs)
print('%d cases' % len(recs))
