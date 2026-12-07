#!/bin/sh
# Builds step 1's converted functions and test cases from the player's own
# SkyrimSE.exe, on Linux x86-64. Everything it writes to OUTDIR is derived
# from the game: keep it private.
#   make_step1.sh SkyrimSE.exe OUTDIR [how many functions, default 400]
set -eu
EXE=$1 OUT=$2 LIMIT=${3:-400}
HERE=$(cd "$(dirname "$0")" && pwd)
ENGINE=$HERE/../../engine
mkdir -p "$OUT"
python3 "$ENGINE/se64.py" discover "$EXE" --output "$OUT/seeds.json" >/dev/null
python3 "$ENGINE/se64.py" lift "$EXE" --seeds "$OUT/seeds.json" --limit "$LIMIT" --output "$OUT/lifted.json" >/dev/null
python3 - "$OUT" <<'PY'
import json, sys
out = sys.argv[1]
d = json.load(open(f"{out}/lifted.json"))
with open(f"{out}/step1_fns.h", "w") as f:
    f.write("/* Generated from the player's own SkyrimSE.exe: private. */\n")
    for fn in d["functions"]:
        f.write(f"X({fn['address']}, {fn['symbol']})\n")
print(f"{len(d['functions'])} functions converted")
PY
CC=${CC:-clang}
[ -s "$OUT/softfloat.a" ] || sh "$ENGINE/build_softfloat_pic64.sh" "$ENGINE/third_party/softfloat" "$OUT/softfloat.a" "$CC" >/dev/null
FLAGS="-O1 -w -I$ENGINE -I$ENGINE/third_party/softfloat/source/include -I$OUT"
$CC $FLAGS -DSTEP1_ORACLE -o "$OUT/step1-oracle" "$HERE/step1.c" "$OUT/lifted.c" "$ENGINE/fp_softfloat.c" "$HERE/native_x64.S" "$OUT/softfloat.a" -lm
"$OUT/step1-oracle" "$EXE" > "$OUT/step1_cases.h"
$CC $FLAGS -DSTEP1_CLI -o "$OUT/step1-check" "$HERE/step1.c" "$OUT/lifted.c" "$ENGINE/fp_softfloat.c" "$OUT/softfloat.a" -lm
"$OUT/step1-check" "$EXE" | tail -3
