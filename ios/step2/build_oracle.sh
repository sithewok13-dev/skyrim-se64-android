#!/bin/bash
# Builds the step 2 oracle (step2-oracle) on an x86 Linux computer, from a
# converted bundle, and checks it is built the way the cases need.
#
#   ios/step2/build_oracle.sh <work dir> <native object> <softfloat lib>
#
# <work dir> holds the convert job's output: bundle/src (the bodies' headers,
# bundle_table.c), gen/grp (the bodies, grouped) and gen/targets.txt.
# <native object> is ios/step1/native_x64.S assembled (step1_native_call);
# <softfloat lib> the Berkeley SoftFloat archive the engine uses.
#
# APPROX=1 (recommended) builds every body and step2.c with the rsqrt/rcp
# switch (engine/approx_switch64.h, -DSE64_APPROX_SWITCH): cases that use
# RSQRTSS/RSQRTPS/RCPSS/RCPPS are then checked against this CPU's own
# instructions and kept with the Zen 4 tables' results (reserved = 1), instead
# of being left out as "differ". Its objects and libraries go in their own
# folders (o-approx, libpc*-approx.so), so they never mix with the plain ones.
# Every body is built with the switch, so every user of the tables (the tested
# functions and everything they call) is covered.
#
# ios/step2/flags.txt is NOT changed for this: it is shared with the phone's
# build, which must never get the switch (it needs x86 RSQRTSS/RCPSS and adds
# a counter to every use).
#
# JOBS (default 1) is how many compilers run at once. Then run the oracle with
#   <work dir>/step2-oracle[-approx] SkyrimSE.exe gen/targets.txt <part> <parts> <out.bin>
set -e
[ $# -eq 3 ] || { sed -n 2,12p "$0"; exit 2; }
W=$(cd "$1" && pwd); NAT=$(realpath "$2"); SF=$(realpath "$3")
HERE=$(cd "$(dirname "$0")" && pwd); REPO=$(cd "$HERE/../.." && pwd); E=$REPO/engine
JOBS=${JOBS:-1}
F="$(cat "$HERE/flags.txt") -fPIC -include $E/compact_boundary64.h -I$W/bundle/src -I$E -I$E/third_party/softfloat/source/include"
BODYF="$F"; SFX=""
if [ "${APPROX:-0}" = 1 ]; then
    case "$(uname -m)" in x86_64|i?86) ;; *) echo "APPROX=1 needs an x86 computer"; exit 1;; esac
    # The switch wraps the two table functions by name: stop if the table
    # header (the bundle's copy, the one the phone uses) no longer has them.
    T=$W/bundle/src/approx_zen4_table64.h; [ -f "$T" ] || T=$E/approx_zen4_table64.h
    for fn in se_zen4_rcp se_zen4_rsqrt; do
        grep -q "static inline uint32_t $fn(uint32_t x)" "$T" || { echo "$T: no $fn(uint32_t): update approx_switch64.h"; exit 1; }
    done
    F="$F -DSE64_APPROX_SWITCH"
    BODYF="$F -include $E/approx_switch64.h"
    SFX="-approx"
    # A quick check that the switch works (both instructions, both settings).
    cc $BODYF -O1 -o "$W/approx_switch_check" "$HERE/approx_switch_check.c" -lm
    "$W/approx_switch_check"
fi
cd "$W"; mkdir -p "o$SFX"
ls gen/grp | xargs -P"$JOBS" -n 20 sh -c 'd=$1; shift; for f; do [ -s $d/$f.o ] || clang '"$BODYF"' -c gen/grp/$f -o $d/$f.o 2>>cerr'"$SFX"'.txt || echo "FAIL $f" >> cerr'"$SFX"'.txt; done' _ "o$SFX"
if grep -q FAIL "cerr$SFX.txt" 2>/dev/null; then echo "$(grep -c FAIL "cerr$SFX.txt") body groups failed to build (cerr$SFX.txt)"; exit 1; fi
clang $(echo "$F" | sed 's/-O1/-O0/') -c bundle/src/bundle_table.c -o "table$SFX.o"
for sh in 0 1 2 3; do
    ls "o$SFX" | awk -v s=$sh -v d="o$SFX" '{n=substr($0,2,5)+0; if (n%4==s) print d"/"$0}' > "l$sh$SFX.txt"
    clang -shared -o "libpc$sh$SFX.so" @"l$sh$SFX.txt"
done
# -rdynamic: the bodies' weak se_approx_* in the .so files resolve to step2.c's.
clang $F -DSTEP2_ORACLE -rdynamic -o "step2-oracle$SFX" "$HERE/step2.c" "$NAT" "$E/fp_softfloat.c" "table$SFX.o" \
    -L. -lpc0$SFX -lpc1$SFX -lpc2$SFX -lpc3$SFX -Wl,-rpath,"$W" -Wl,--whole-archive "$SF" -Wl,--no-whole-archive -lm
if [ -n "$SFX" ]; then
    # Every library must use the executable's switch, not a copy of its own.
    nm -D "step2-oracle$SFX" | grep -q ' B se_approx_host$' || { echo "step2-oracle$SFX does not export se_approx_host"; exit 1; }
fi
echo "built $W/step2-oracle$SFX"
