#!/usr/bin/env python3
"""Groups the full bundle's body files 64 to a compile unit (as the Android
build does, it compiles about 3x faster than one file each), and lists the
main program's functions for the test.

  make_groups.py BUNDLE_DIR OUT_DIR

Writes OUT_DIR/grp/gNNNNN.c (each #includes 64 body files by name; compile
with -I BUNDLE_DIR/src) and OUT_DIR/targets.txt (one hex address a line).
Everything here is derived from the player's own SkyrimSE.exe: keep it
private."""
import json, os, sys

bundle, out = sys.argv[1], sys.argv[2]
MAIN_SHA = '9b0fc7880c4b12d436bfb59bcae64868f176dbc04010adbd9bc2ecb64bc8ed3f'
names = sorted(n for n in os.listdir(os.path.join(bundle, 'src')) if n.startswith('body_') and n.endswith('.c'))
os.makedirs(os.path.join(out, 'grp'), exist_ok=True)
N = 64
for i in range(0, len(names), N):
    with open(os.path.join(out, 'grp', 'g%05d.c' % (i // N)), 'w') as f:
        f.writelines('#include "%s"\n' % n for n in names[i:i + N])
m = json.load(open(os.path.join(bundle, 'manifest.json')))
targets = sorted(int(e['target'], 16) for e in m['entries'] if e['image_sha256'] == MAIN_SHA)
with open(os.path.join(out, 'targets.txt'), 'w') as f:
    f.writelines('%x\n' % t for t in targets)
print('%d body files in %d groups, %d main-program functions' % (len(names), (len(names) + N - 1) // N, len(targets)))
