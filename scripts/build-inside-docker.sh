#!/usr/bin/env bash
# Inside-container reproducible build pipeline for Skyrim SE (GOG 1.6.1179.0) ARM64 Android APK.
# Expects mounts:
#   /repo :ro   this repository
#   /gog  :ro   user's legally owned GOG Skyrim SE 1.6.1179.0 directory
#   /work :rw   build cache & intermediate generated C/O/SO artifacts
#   /out  :rw   final signed APK + SHA256SUMS
set -euo pipefail
set -E
on_err() {
  local rc=$?
  echo "ERROR: build-inside-docker.sh failed at line ${BASH_LINENO[0]} (exit $rc): ${BASH_COMMAND}" >&2
}
trap on_err ERR

REPO=/repo
ENG=/repo/engine
COOP=/repo/coop-server
GOG=/gog
WORK=/work
OUT=/out
JOBS="${SE64_JOBS:-$(nproc)}"
STAGE="${SE64_STAGE:-all}"
MODE="${SE64_MODE:-expert}"
VERSION_NAME="${SE64_VERSION_NAME:-0.1.0-se64}"
VERSION_CODE="${SE64_VERSION_CODE:-11}"

if [ "$MODE" != "expert" ] && [ "$MODE" != "lazy" ]; then
  echo "ERROR: Invalid SE64_MODE='$MODE' (expected 'expert' or 'lazy')" >&2
  exit 2
fi

NDK="${ANDROID_NDK_HOME:-/opt/android-ndk}"
SDK="${ANDROID_HOME:-/opt/android-sdk}"
HOST_BIN="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin"
CC="$HOST_BIN/aarch64-linux-android33-clang"
CXX="$HOST_BIN/aarch64-linux-android33-clang++"
AR="$HOST_BIN/llvm-ar"
NM="$HOST_BIN/llvm-nm"
READELF="$HOST_BIN/llvm-readelf"
OBJDUMP="$HOST_BIN/llvm-objdump"
STRIP="$HOST_BIN/llvm-strip"
PY="${SE64_VENV:-/opt/se64-venv}/bin/python3"

PINNED_EXE_SHA256="9b0fc7880c4b12d436bfb59bcae64868f176dbc04010adbd9bc2ecb64bc8ed3f"
PINNED_XAUDIO_SHA256="f8636ccc37bbfc84107992b60e4226eb7237417112267ed64b08f72983ac4314"

export PYTHONDONTWRITEBYTECODE=1
export PYTHONPATH="$ENG"
export CARGO_HOME="${CARGO_HOME:-/opt/cargo}"
mkdir -p "$WORK/libs" "$WORK/jnilibs/arm64-v8a" "$OUT"

fix_host_ownership() {
  if [ -n "${SE64_HOST_UID:-}" ] && [ -n "${SE64_HOST_GID:-}" ]; then
    chown -R "${SE64_HOST_UID}:${SE64_HOST_GID}" "$WORK" "$OUT" 2>/dev/null || true
  fi
}
trap fix_host_ownership EXIT

want_stage() {
  [ "$STAGE" = "all" ] || [ "$STAGE" = "$1" ]
}

# Run a shell script from read-only /repo after stripping any Windows CR (\r),
# preserving $0 as the original script path so relative `dirname "$0"` lookups
# still resolve inside /repo/engine/...!
run_lf_sh() {
  local src="$1"
  shift
  local body
  body="$(tr -d '\r' < "$src")"
  bash -c "$body" "$src" "$@"
}

# ------------------------------------------------------------------------------
# Stage 1: Verify GOG SkyrimSE.exe pin (Expert AOT mode only; Lazy mode is 100% clean-room)
# ------------------------------------------------------------------------------
if [ "$MODE" = "lazy" ]; then
  echo "=== [1/8] Clean-room Lazy JIT Mode (zero /gog input required) ==="
else
  echo "=== [1/8] Verifying /gog/SkyrimSE.exe (GOG 1.6.1179.0) ==="
  test -s "$GOG/SkyrimSE.exe"
  GOT_SHA="$(sha256sum "$GOG/SkyrimSE.exe" | awk '{print $1}')"
  if [ "$GOT_SHA" != "$PINNED_EXE_SHA256" ]; then
    echo "ERROR: Expected GOG 1.6.1179.0 SHA-256 $PINNED_EXE_SHA256, got $GOT_SHA" >&2
    exit 2
  fi
  echo "OK: SkyrimSE.exe verified ($GOT_SHA)"
fi

# ------------------------------------------------------------------------------
# Stage 2: Berkeley SoftFloat-3e (PIC, ARM64)
# ------------------------------------------------------------------------------
if want_stage "deps" || [ "$STAGE" = "all" ]; then
  echo "=== [2/8] Building Berkeley SoftFloat-3e (ARM64 PIC) ==="
  if [ ! -s "$WORK/softfloat-arm64.a" ]; then
    run_lf_sh "$ENG/build_softfloat_pic64.sh" \
      "$ENG/third_party/softfloat" \
      "$WORK/softfloat-arm64.a" \
      "$CC" "$AR"
  fi
  ls -lh "$WORK/softfloat-arm64.a"

  # ----------------------------------------------------------------------------
  # Stage 3: FFmpeg 6.1.2 static ARM64 subset (bink + wmav2/wmapro)
  # ----------------------------------------------------------------------------
  echo "=== [3/8] Building FFmpeg 6.1.2 ARM64 static subset ==="
  mkdir -p "$WORK/ffmpeg-arm64/src"
  ln -sf /opt/upstream/ffmpeg/ffmpeg-6.1.2.tar.xz "$WORK/ffmpeg-arm64/src/ffmpeg-6.1.2.tar.xz"
  ln -sf /opt/upstream/ffmpeg/ffmpeg-6.1.2.tar.xz.sha256 "$WORK/ffmpeg-arm64/src/ffmpeg-6.1.2.tar.xz.sha256"
  SE64_FFMPEG_ROOT="$WORK/ffmpeg-arm64" \
  SE64_FFMPEG_ARM64="$WORK/ffmpeg-arm64/install" \
  SE64_FFMPEG_JOBS="$JOBS" \
  ANDROID_NDK_HOME="$NDK" \
    run_lf_sh "$ENG/armrun/build-ffmpeg-arm64.sh"

  # ----------------------------------------------------------------------------
  # Stage 4: SDL2 + DXVK-Native (libSDL2.so, libse64_d3d11.so, libse64_dxgi.so)
  # ----------------------------------------------------------------------------
  echo "=== [4/8] Building SDL2 + DXVK-Native (ARM64 Vulkan, -O2 LSE + SE64 fused patches) ==="
  DXVK_SRC=/opt/upstream/dxvk-android/android/app/jni/dxvk
  SDL2_SRC=/opt/upstream/dxvk-android/android/app/jni/SDL2
  if [ ! -s "$WORK/dxvk-arm64/libse64_d3d11.so" ] || [ ! -s "$WORK/dxvk-arm64/SDL2/libSDL2.so" ]; then
    DXVK_PATCHED="$WORK/dxvk-src-patched"
    DXVK_CMAKE="$WORK/dxvk-cmake-d3d11"
    rm -rf "$DXVK_PATCHED" "$DXVK_CMAKE" "$WORK/dxvk-arm64"
    cp -a "$DXVK_SRC" "$DXVK_PATCHED"
    cp -a "$ENG/d3d11" "$DXVK_CMAKE"
    sed -i 's/\r$//' "$DXVK_CMAKE/CMakeLists.txt" "$DXVK_CMAKE/dxvk-se64-bgravtx.patch"
    sed -i 's/PRIVATE -O1/PRIVATE -O2 -march=armv8.2-a+lse/g; s/platform_se64\.cpp/platform_offscreen.cpp/g' "$DXVK_CMAKE/CMakeLists.txt"
    (
      cd "$DXVK_PATCHED"
      for pf in dxvk-se64-dxvkopt.patch dxvk-se64-dxvkslice.patch dxvk-se64-fbds-copy.patch \
                dxvk-se64-presentcb.patch dxvk-se64-qdeadlock.patch dxvk-se64-fused72.patch \
                dxvk-se64-fused73.patch dxvk-se64-gpu77.patch; do
        [ -f "$ENG/d3d11/$pf" ] && tr -d '\r' < "$ENG/d3d11/$pf" | patch -p1 --no-backup-if-mismatch
      done
    )
    mkdir -p "$WORK/dxvk-arm64"
    cmake -S "$DXVK_CMAKE" -B "$WORK/dxvk-arm64" -G Ninja \
      -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
      -DANDROID_NDK="$NDK" \
      -DANDROID_ABI=arm64-v8a \
      -DANDROID_PLATFORM=android-33 \
      -DANDROID_STL=c++_shared \
      -DCMAKE_BUILD_TYPE=Release \
      -DDXVK_SOURCE="$DXVK_PATCHED" \
      -DSDL2_SOURCE="$SDL2_SRC" \
      -DSE64_CPUFEATURES="$NDK/sources/android/cpufeatures" \
      -DSHADER_COMPILER="$(command -v glslangValidator)" \
      -DSE64_SDL_PRESENTATION=OFF \
      -DSE64_DXVK_BGRAVTX=ON \
      -DCMAKE_SHARED_LINKER_FLAGS="-Wl,-z,max-page-size=16384"
    cmake --build "$WORK/dxvk-arm64" --target se64_d3d11 se64_dxgi SDL2 -j"$JOBS"
  fi
  cp -L "$WORK/dxvk-arm64/libse64_d3d11.so" "$WORK/jnilibs/arm64-v8a/"
  cp -L "$WORK/dxvk-arm64/libse64_dxgi.so"  "$WORK/jnilibs/arm64-v8a/"
  cp -L "$WORK/dxvk-arm64/SDL2/libSDL2.so"  "$WORK/jnilibs/arm64-v8a/"
  cp -L "$NDK/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" \
        "$WORK/jnilibs/arm64-v8a/"

  # ----------------------------------------------------------------------------
  # Stage 5: libse64_bink1.so + D3D11/DXGI Guest Bridges
  # ----------------------------------------------------------------------------
  echo "=== [5/8] Building libse64_bink1.so + D3D11/DXGI Guest Bridges ==="
  FFMPEG="$WORK/ffmpeg-arm64/install"
  "$CC" -std=gnu11 -O2 -ffp-contract=off -pthread -fPIC -march=armv8.2-a \
    -I"$ENG" -I"$FFMPEG/include" -c "$ENG/bink1_native64.c" -o "$WORK/bink1.o"
  "$CC" -shared -Wl,--no-undefined -Wl,-z,max-page-size=16384 -Wl,-soname,libse64_bink1.so \
    -o "$WORK/jnilibs/arm64-v8a/libse64_bink1.so" "$WORK/bink1.o" \
    -Wl,--start-group "$FFMPEG/lib/libavformat.a" "$FFMPEG/lib/libavcodec.a" \
    "$FFMPEG/lib/libswscale.a" "$FFMPEG/lib/libswresample.a" "$FFMPEG/lib/libavutil.a" -Wl,--end-group \
    -lm -ldl -llog -landroid

  SE64_BRIDGE_BSYMBOLIC=1 \
  SE64_GUEST_BRIDGE_OUT="$WORK/bridges" \
  SE64_D3D11_PROVIDER="$WORK/jnilibs/arm64-v8a/libse64_d3d11.so" \
  SE64_DXGI_PROVIDER="$WORK/jnilibs/arm64-v8a/libse64_dxgi.so" \
  SE64_DXVK_NATIVE_INCLUDE="$DXVK_SRC/include/native" \
  CXX="$CXX" NM="$NM" \
    run_lf_sh "$ENG/d3d11/build-guest-bridges.sh" arm64
  cp -L "$WORK/bridges/libse64_d3d11_guest_bridge.so" "$WORK/jnilibs/arm64-v8a/"
  cp -L "$WORK/bridges/libse64_dxgi_guest_bridge.so"  "$WORK/jnilibs/arm64-v8a/"
fi

# ------------------------------------------------------------------------------
# Stage 6: Clean-room SE64Coop.esp + Rust Android Co-op Client Sidecar
# ------------------------------------------------------------------------------
if want_stage "esp" || want_stage "sidecar" || [ "$STAGE" = "all" ]; then
  echo "=== [6a/8] Generating clean-room 41-record SE64Coop.esp ==="
  "$PY" "$ENG/gen_se64coop_esp.py" --out "$WORK/SE64Coop.esp"
  ls -lh "$WORK/SE64Coop.esp"
fi

if want_stage "sidecar" || [ "$STAGE" = "all" ]; then
  echo "=== [6b/8] Building Rust Android ARM64 Co-op Client Sidecar ==="
  if [ ! -s "$WORK/libse64_coop_sidecar.so" ]; then
    mkdir -p "$WORK/coop-build"
    cp -a "$COOP/." "$WORK/coop-build/"
    (
      cd "$WORK/coop-build"
      CARGO_TARGET_AARCH64_LINUX_ANDROID_LINKER="$CC" \
      CC_aarch64_linux_android="$CC" \
      AR_aarch64_linux_android="$AR" \
      RUSTFLAGS="-C link-arg=-Wl,-z,max-page-size=16384" \
        cargo build --release --locked --offline --target aarch64-linux-android -p coop-client-sidecar
      cp target/aarch64-linux-android/release/coop-client-sidecar "$WORK/libse64_coop_sidecar.so"
    )
  fi
  ls -lh "$WORK/libse64_coop_sidecar.so"
fi

# ------------------------------------------------------------------------------
# Stage 7: Static Recompilation (Expert) OR Clean-Room Cranelift JIT + Driver (Lazy)
# ------------------------------------------------------------------------------
if [ "$MODE" = "lazy" ] && { want_stage "lift" || want_stage "driver" || [ "$STAGE" = "all" ]; }; then
  echo "=== [7a/8] Building Clean-Room ARM64 Cranelift JIT + 41 Clang -O2 Hot Kernels (libse64jit.so) ==="
  JIT_TARGET="${SE64_JIT_TARGET_DIR:-$WORK/jit-target-arm64}"
  JIT_CARGO_HOME="${SE64_JIT_CARGO_HOME:-$CARGO_HOME}"
  mkdir -p "$JIT_TARGET"
  CARGO_HOME="$JIT_CARGO_HOME" \
  CARGO_TARGET_DIR="$JIT_TARGET" \
  CARGO_TARGET_AARCH64_LINUX_ANDROID_LINKER="$CC" \
  ANDROID_NDK_BIN="$HOST_BIN" \
  RUSTFLAGS="-C link-arg=-Wl,-z,max-page-size=16384" \
    cargo build --release --locked --offline --target aarch64-linux-android \
      --manifest-path "$ENG/jit/Cargo.toml"
  "$STRIP" --strip-unneeded \
    -o "$WORK/jnilibs/arm64-v8a/libse64jit.so" \
    "$JIT_TARGET/aarch64-linux-android/release/libse64jit.so"
  "$PY" "$ENG/dso_tls_audit64.py" --dso "$WORK/jnilibs/arm64-v8a/libse64jit.so" --readelf "$READELF"
  ls -lh "$WORK/jnilibs/arm64-v8a/libse64jit.so"

  # Ensure no stale Expert AOT libraries remain in jnilibs when building Lazy APK.
  rm -f "$WORK/jnilibs/arm64-v8a/libse64bodybundle.so" \
        "$WORK/jnilibs/arm64-v8a/libse64bodybaseline.so" \
        "$WORK/jnilibs/arm64-v8a/libse64native.so" \
        "$WORK/jnilibs/arm64-v8a/libse64_original_reverb.so"

  echo "=== [7b/8] Generating Clean-Room Driver Stage (zero SkyrimSE.exe input) ==="
  DRV_STAGE="$WORK/driver-stage-lazy"
  rm -rf "$DRV_STAGE"
  mkdir -p "$DRV_STAGE/inputs" "$DRV_STAGE/lib"
  "$PY" "$ENG/cleanroom_driver64.py" \
    --meta "$ENG/cleanroom_gog1179_meta.json" \
    --out "$DRV_STAGE"
  cp -L "$WORK/jnilibs/arm64-v8a/"*.so "$DRV_STAGE/lib/"
  cp "$WORK/softfloat-arm64.a" "$DRV_STAGE/inputs/softfloat.a"
  "$CC" -std=gnu11 -O1 -ffp-contract=off -pthread -fPIC -march=armv8.2-a \
    -I"$ENG" -I"$DRV_STAGE" -c "$DRV_STAGE/translated.c" -o "$DRV_STAGE/inputs/translated-current-arm64.o"
  printf '/* empty continuation unit */\n' > "$WORK/empty.c"
  "$CC" -std=gnu11 -O2 -fPIC -march=armv8.2-a -c "$WORK/empty.c" -o "$DRV_STAGE/inputs/empty-current-arm64.o"

  echo "=== [7c/8] Compiling Clean-Room libse64_driver_exec.so + libmain.so ==="
  DRV_OUT="$WORK/current-driver-lazy"
  rm -rf "$DRV_OUT" && mkdir -p "$DRV_OUT"
  TRANSLATED_SHA="$(sha256sum "$DRV_STAGE/translated.c" | awk '{print $1}')"
  POOL_OBJ_SHA="$(sha256sum "$DRV_STAGE/inputs/translated-current-arm64.o" | awk '{print $1}')"
  CONT_OBJ_SHA="$(sha256sum "$DRV_STAGE/inputs/empty-current-arm64.o" | awk '{print $1}')"
  SE64_ANDROID_NDK="$NDK" \
  SE64_ANDROID_BUILD_PROFILE=sd8gen1 \
  SE64_ANDROID_LINKAGE=exec \
  SE64_REGION_INDEX=1 \
  SE64_MANAGED_IDENTITY_BUILD=1 \
  SE64_PRESENT_AHB_BUILD=1 \
  SE64_DRIVER_SOURCE="$DRV_STAGE" \
  SE64_ARMFULL="$DRV_STAGE" \
  SE64_POOL_OBJECT="$DRV_STAGE/inputs/translated-current-arm64.o" \
  SE64_TRANSLATED_OBJECT="$DRV_STAGE/inputs/empty-current-arm64.o" \
  SE64_TRANSLATED_SHA256="$TRANSLATED_SHA" \
  SE64_POOL_OBJECT_SHA256="$POOL_OBJ_SHA" \
  SE64_TRANSLATED_OBJECT_SHA256="$CONT_OBJ_SHA" \
  SE64_SOFTFLOAT_ARCHIVE="$WORK/softfloat-arm64.a" \
  SE64_FP_SOURCE="$ENG/fp_softfloat.c" \
  SE64_FP_CFLAGS="-DSE_FP_NATIVE_FAST" \
  SE64_DRIVER_EXTRA_CFLAGS="-DSE64_POSTPREFIX_SWAP_DEFAULT=1 -DSE64_EPOCH_APPEND64=1 -I$DRV_STAGE" \
  SE64_SDL_INCLUDE="/opt/upstream/dxvk-android/android/app/jni/SDL2/include" \
  SE64_FFMPEG_ARM64="$WORK/ffmpeg-arm64/install" \
  SE64_DRIVER_OUT="$DRV_OUT" \
    run_lf_sh "$ENG/android/build-driver-libmain.sh"

  "$PY" "$ENG/driver_exports64.py" check --driver "$DRV_OUT/libse64_driver_exec.so" --nm "$NM"
  if "$READELF" --dyn-syms "$DRV_OUT/libse64_driver_exec.so" | grep -Eq "[[:space:]]se_f_[[:alnum:]_]+$"; then
    echo "ERROR: se_f_* symbol leaked into clean-room Lazy driver!" >&2; exit 2
  fi
  DR_BAD="$("$OBJDUMP" -d "$DRV_OUT/libse64_driver_exec.so" | grep -cE "\b(stlur|ldapur)[bhw]?\b" || true)"
  echo "LRCPC2_AUDIT: driver=$DR_BAD"
  test "$DR_BAD" -eq 0

  cp "$DRV_OUT/libse64_driver_exec.so" "$WORK/jnilibs/arm64-v8a/"
  cp "$DRV_OUT/libmain.so"             "$WORK/jnilibs/arm64-v8a/"
elif [ "$MODE" = "expert" ] && { want_stage "lift" || want_stage "driver" || [ "$STAGE" = "all" ]; }; then
  # Extract required 64-bit DirectX redistributable DLLs from GOG __redist/DirectX/*.cab
  # (or loose 64-bit DLLs in /gog), validating the exact pinned SHA-256 so a stale cached
  # file, a mod proxy (e.g. SSE Engine Fixes d3dx9_42.dll), or a 32-bit SysWOW64 DLL can
  # never silently slip into Stage 7b.
  PINNED_D3DX9_SHA256="1d6f5aa25ac2f1e55d3fd89cd5b33edd4de3709bf0353c75ab8645cebc087fa5"
  PINNED_X3DAUDIO_SHA256="9460709339701ad471a5cabe6365355f4d586dc4fcb86507c1331839dc555446"
  REDIST_DIR="$WORK/redist"
  mkdir -p "$REDIST_DIR"
  sha_matches() {
    [ -s "$1" ] && [ "$(sha256sum "$1" | awk '{print $1}')" = "$2" ]
  }
  extract_dx_dll() {
    local dll="$1" cab="$2" want_sha="$3"
    if sha_matches "$REDIST_DIR/$dll" "$want_sha"; then
      return 0
    fi
    rm -f "$REDIST_DIR/$dll"
    # 1. Prefer the official GOG DirectX redistributable cabinet (case-insensitive search)
    local cand=""
    for p in "$GOG/__redist/DirectX/$cab" "$GOG/DirectX/$cab" "$GOG/$cab"; do
      if [ -s "$p" ]; then cand="$p"; break; fi
    done
    if [ -z "$cand" ]; then
      cand="$(find "$GOG" -maxdepth 3 -type f -iname "$cab" 2>/dev/null | head -1 || true)"
    fi
    if [ -n "$cand" ]; then
      local tmpdir
      tmpdir="$(mktemp -d /tmp/se64_cab.XXXXXX)"
      cabextract -q -d "$tmpdir" -F "$dll" "$cand" || true
      local extracted
      extracted="$(find "$tmpdir" -maxdepth 1 -type f -iname "$dll" | head -1 || true)"
      if [ -n "$extracted" ] && sha_matches "$extracted" "$want_sha"; then
        mv "$extracted" "$REDIST_DIR/$dll"
        rm -rf "$tmpdir"
        echo "OK: Extracted $dll from $cand ($want_sha)"
        return 0
      fi
      rm -rf "$tmpdir"
    fi
    # 2. Fall back to a loose 64-bit DLL directly in /gog (case-insensitive)
    local loose=""
    if [ -s "$GOG/$dll" ]; then
      loose="$GOG/$dll"
    else
      loose="$(find "$GOG" -maxdepth 1 -type f -iname "$dll" 2>/dev/null | head -1 || true)"
    fi
    if [ -n "$loose" ]; then
      local got_sha
      got_sha="$(sha256sum "$loose" | awk '{print $1}')"
      if [ "$got_sha" = "$want_sha" ]; then
        cp "$loose" "$REDIST_DIR/$dll"
        echo "OK: Verified loose $dll from $loose ($want_sha)"
        return 0
      fi
      echo "ERROR: Found $loose, but SHA-256 mismatch!" >&2
      echo "  Expected 64-bit DirectX June 2010 $dll SHA-256: $want_sha" >&2
      echo "  Got: $got_sha" >&2
      echo "  (Common causes: a 32-bit DLL copied from C:\\Windows\\SysWOW64 instead of C:\\Windows\\System32, or a mod proxy like SSE Engine Fixes.)" >&2
      echo "  Fix: keep the original GOG __redist\\DirectX\\$cab in your GOG folder, OR copy the 64-bit C:\\Windows\\System32\\$dll into your GOG folder." >&2
      return 1
    fi
    echo "ERROR: Required 64-bit $dll (or $cab) not found in /gog." >&2
    echo "  Expected SHA-256: $want_sha" >&2
    echo "  Fix: ensure GOG's __redist\\DirectX\\$cab is present, OR copy 64-bit C:\\Windows\\System32\\$dll (NOT SysWOW64!) into your GOG folder." >&2
    return 1
  }
  extract_dx_dll "d3dx9_42.dll" "Aug2009_d3dx9_42_x64.cab" "$PINNED_D3DX9_SHA256" || exit 2
  extract_dx_dll "X3DAudio1_7.dll" "Feb2010_X3DAudio_x64.cab" "$PINNED_X3DAUDIO_SHA256" || exit 2
  extract_dx_dll "XAudio2_7.dll" "Jun2010_XAudio_x64.cab" "$PINNED_XAUDIO_SHA256" || true
  export SE64_D3DX9_DLL="$REDIST_DIR/d3dx9_42.dll"
  export SE64_X3DAUDIO_DLL="$REDIST_DIR/X3DAudio1_7.dll"

  echo "=== [7a/8] Generating Cold Prefix + Driver Sources from SkyrimSE.exe ==="
  PREFIX_DIR="$WORK/prefix"
  mkdir -p "$PREFIX_DIR"
  if [ ! -s "$PREFIX_DIR/baseline-driver.c" ] || [ ! -s "$PREFIX_DIR/translated-declarations.h" ]; then
    "$PY" - "$GOG/SkyrimSE.exe" "$PREFIX_DIR" "$ENG" <<'PY'
import json, re, sys
from pathlib import Path
import cpp_batch, crt_prefix, file_copy_prefix
exe, out, eng = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
default_ini = exe.parent / "Skyrim_Default.ini"
if not default_ini.is_file():
    raise FileNotFoundError(f"Missing {default_ini} in GOG directory")
file_copy_prefix.SOURCE_BYTES = default_ini.read_bytes()
# WinMain/module_a prefix requires the complete original C++ initializer table (11130 callbacks)
cpp_batch.CPP_COUNT = 11130
targets_file = eng / "module_a_prefix_targets.json"
base_targets = list(cpp_batch.OBSERVED_TARGETS) + [0x140d02b90]
if targets_file.is_file():
    extra_targets = [int(t, 16) for t in json.loads(targets_file.read_text())["targets"]]
else:
    cpp_batch.OBSERVED_TARGETS = list(base_targets)
    disc = out.parent / "prefix-disc"
    crt_prefix.prepare(exe, disc, 1, initializers=True, synchronization=True,
                       initializer_stage="module_a_prefix", entry_only=True, discovery_only=True)
    extra_targets = [int(t, 16) for t in json.loads((disc / "discovered-original-targets.json").read_text())["targets"]]
cpp_batch.OBSERVED_TARGETS = sorted(set(base_targets) | set(extra_targets))
crt_prefix.prepare(exe, out, 1, initializers=True, synchronization=True,
                   initializer_stage="module_a_prefix", entry_only=True)
# Split declarations header + baseline-driver.c for downstream pool/NT driver pipeline
tc = (out / "translated.c").read_text()
fns = re.findall(r'^int (se_f_[0-9a-f]+)\(', tc, re.M)
if not fns:
    raise RuntimeError("No lifted functions found in translated.c")
(out / "translated-declarations.h").write_text(
    '#include "runtime.h"\n' + ''.join(f'int {n}(SeCpu*);\n' for n in fns)
)
drv = (out / "driver.c").read_text()
if '#include "translated.c"' not in drv:
    raise RuntimeError('Expected #include "translated.c" in generated driver.c')
(out / "baseline-driver.c").write_text(
    drv.replace('#include "translated.c"', '#include "translated-declarations.h"', 1)
)
print(f"PREFIX_SPLIT_OK: {len(fns)} functions -> translated-declarations.h + baseline-driver.c")
PY
  fi

  if want_stage "lift" || [ "$STAGE" = "all" ]; then
  echo "=== [7b/8] Lifting Full AOT Body Bundle (libse64bodybaseline.so + libse64bodybundle.so) ==="
  BUNDLE_SRC="$WORK/bundle-src"
  BUNDLE_ARM="$WORK/bundle-arm64"
  HARVEST_DIR="$WORK/harvest"
  # Cap parallel Clang workers by container RAM (~1.5 GiB/worker) so high-core Windows/WSL2
  # hosts don't OOM-kill Clang when compiling the largest lifted translation units concurrently.
  COMPILE_JOBS="${SE64_COMPILE_JOBS:-$JOBS}"
  if [ -z "${SE64_COMPILE_JOBS:-}" ] && [ -r /proc/meminfo ]; then
    MEM_KB="$(awk '/^MemTotal:/ {print $2}' /proc/meminfo 2>/dev/null || echo 0)"
    if [ "${MEM_KB:-0}" -gt 0 ]; then
      RAM_JOBS=$(( MEM_KB / 1572864 ))
      if [ "$RAM_JOBS" -lt 2 ]; then RAM_JOBS=2; fi
      if [ "$RAM_JOBS" -lt "$COMPILE_JOBS" ]; then
        echo "NOTE: Container RAM is $(( MEM_KB / 1048576 )) GiB; capping parallel Clang workers from $COMPILE_JOBS to $RAM_JOBS (set SE64_COMPILE_JOBS to override)."
        COMPILE_JOBS="$RAM_JOBS"
      fi
    fi
  fi
  # Upgrade check: older builds only lifted --pdata-all (~92k targets) without vtable/pointer-table/
  # LEA/jump-table/direct-call leaf harvesting (~150k+ targets). If an older manifest (<140k) exists,
  # preserve it as --group-manifest so bundle_compile64.py gets 100% cache hits on already-compiled .o files!
  PRIOR_GROUP_MANIFEST="$WORK/prior-group-manifest.json"
  if [ -s "$BUNDLE_SRC/manifest.json" ] && [ -s "$WORK/jnilibs/arm64-v8a/libse64bodybundle.so" ]; then
    OLD_COUNT="$("$PY" -c 'import json,sys; print(int(json.load(open(sys.argv[1])).get("count",0)))' "$BUNDLE_SRC/manifest.json" 2>/dev/null || echo 0)"
    if [ "${OLD_COUNT:-0}" -lt 140000 ] || ! grep -qi '0x140d01e68' "$BUNDLE_SRC/manifest.json"; then
      echo "NOTE: Upgrading Stage 7b bundle (count=$OLD_COUNT) to include missing switch targets (reusing cached .o files via --group-manifest)."
      cp -f "$BUNDLE_SRC/manifest.json" "$PRIOR_GROUP_MANIFEST"
      rm -f "$WORK/jnilibs/arm64-v8a/libse64bodybundle.so" "$WORK/jnilibs/arm64-v8a/libse64bodybaseline.so" "$BUNDLE_ARM/libse64bodybundle.so"
    elif ! "$PY" -c 'import hashlib,json,sys; sys.exit(0 if json.load(open(sys.argv[1])).get("runtime_sha256")==hashlib.sha256(open(sys.argv[2],"rb").read()).hexdigest() else 1)' "$BUNDLE_SRC/manifest.json" "$ENG/runtime.h"; then
      # The driver refuses every body built against another runtime.h (its sha is pinned at
      # generation time), and every body compiles runtime.h in: re-lift and recompile them all.
      # No --group-manifest here, the cached .o files miss anyway.
      echo "NOTE: engine/runtime.h changed since the Stage 7b bundle was built: re-lifting and recompiling the whole bundle (slow, once)."
      rm -f "$WORK/jnilibs/arm64-v8a/libse64bodybundle.so" "$WORK/jnilibs/arm64-v8a/libse64bodybaseline.so" "$BUNDLE_ARM/libse64bodybundle.so"
    fi
  fi
  if [ ! -s "$WORK/jnilibs/arm64-v8a/libse64bodybundle.so" ]; then
    mkdir -p "$BUNDLE_SRC" "$BUNDLE_ARM" "$WORK/bundle-cache" "$HARVEST_DIR/vt"
    if [ ! -s "$HARVEST_DIR/jumptables.json" ]; then
      echo "  [7b.1] Scanning MSVC switch/jump tables in SkyrimSE.exe..."
      "$PY" "$ENG/jumptable_scan64.py" "$GOG/SkyrimSE.exe" "$HARVEST_DIR/jumptables.json"
    fi
    if [ ! -s "$HARVEST_DIR/vt/local-indirect-targets.json" ]; then
      echo "  [7b.2] Harvesting RTTI vtables, pointer tables, LEA callbacks & chained .pdata roots..."
      "$PY" "$ENG/vtarget_harvest64.py" \
        --image "$GOG/SkyrimSE.exe" \
        --local-indirect-targets "$HARVEST_DIR/jumptables.json" \
        --output "$HARVEST_DIR/vt" \
        --jobs "$JOBS"
    fi
    SKIP_LIFT=0
    if [ -s "$BUNDLE_SRC/manifest.json" ] && [ -s "$BUNDLE_SRC/src/bundle_table.c" ]; then
      if "$PY" - "$BUNDLE_SRC/manifest.json" "$ENG/runtime.h" "$PINNED_EXE_SHA256" <<'PY'
import hashlib, json, sys
from pathlib import Path
m = json.loads(Path(sys.argv[1]).read_text())
rh = hashlib.sha256(Path(sys.argv[2]).read_bytes()).hexdigest()
targets = {str(e.get("target", "")).lower() for e in m.get("entries", [])}
ok = (
    m.get("main_image_sha256") == sys.argv[3]
    and m.get("runtime_sha256") == rh
    and int(m.get("count", 0)) >= 140000
    and "0x140d01e68" in targets
)
sys.exit(0 if ok else 1)
PY
      then
        SKIP_LIFT=1
        echo "OK: Reusing existing lifted full bundle sources in $BUNDLE_SRC (manifest verified)"
      fi
    fi
    if [ "$SKIP_LIFT" -eq 0 ]; then
      if [ -s "$BUNDLE_SRC/manifest.json" ] && [ ! -s "$PRIOR_GROUP_MANIFEST" ]; then
        OLD_COUNT="$("$PY" -c 'import json,sys; print(int(json.load(open(sys.argv[1])).get("count",0)))' "$BUNDLE_SRC/manifest.json" 2>/dev/null || echo 0)"
        if [ "${OLD_COUNT:-0}" -gt 50000 ]; then
          cp -f "$BUNDLE_SRC/manifest.json" "$PRIOR_GROUP_MANIFEST"
        fi
      fi
      "$PY" "$ENG/body_bundle64.py" \
        --pdata-all \
        --local-indirect-targets "$HARVEST_DIR/vt/local-indirect-targets.json" \
        --seed-profile "$ENG/arm64-play-hot-input65.json" \
        --seed-profile "$ENG/arm64-play-hot-tab-20261110.json" \
        --seed-profile "$ENG/arm64-switch-fallback-seeds.json" \
        --image "$GOG/SkyrimSE.exe" \
        --output "$BUNDLE_SRC" \
        --extension-dir "$ENG" \
        --runtime-dir "$ENG" \
        --relift --static-tail-closure --static-call-closure \
        --cache-body-tls --opaque-body-tls --memoize-body-tls \
        --region-epoch --register-spans \
        --register-span-targets "$ENG/arm64-pgo-input44.json" \
        --jobs "$JOBS"
    fi

    GROUP_MANIFEST_ARGS=()
    if [ -s "$PRIOR_GROUP_MANIFEST" ]; then
      if "$PY" - "$PRIOR_GROUP_MANIFEST" "$BUNDLE_SRC/manifest.json" <<'PY'
import json, sys
old = {e["target"] for e in json.load(open(sys.argv[1])).get("entries", [])}
cur = {e["target"] for e in json.load(open(sys.argv[2])).get("entries", [])}
sys.exit(0 if old and old.issubset(cur) else 1)
PY
      then
        GROUP_MANIFEST_ARGS=(--group-manifest "$PRIOR_GROUP_MANIFEST")
        echo "OK: Pinning prior bundle groups from $PRIOR_GROUP_MANIFEST to preserve cached .o objects"
      fi
    fi

    "$PY" "$ENG/bundle_compile64.py" \
      --bundle "$BUNDLE_SRC" \
      --output "$BUNDLE_ARM" \
      --cache "$WORK/bundle-cache" \
      --cc "$CC" \
      --android-build-profile sd8gen1 \
      --opt 1 --bind-local-functions \
      "${GROUP_MANIFEST_ARGS[@]}" \
      --cflag=-DSE64_REGION_INDEX=1 \
      --cflag=-DSE64_REGION_LOOKUP64=1 \
      --cflag=-DSE64_REGION_EPOCH64=1 \
      --cflag=-ftls-model=global-dynamic \
      --cflag=-fno-inline-functions \
      --softfloat "$WORK/softfloat-arm64.a" \
      --ldflag=-Wl,-z,max-page-size=16384 \
      --timeout 1800 \
      --deadline 86400 \
      --jobs "$COMPILE_JOBS"

    "$PY" "$ENG/dso_tls_audit64.py" --dso "$BUNDLE_ARM/libse64bodybundle.so" --readelf "$READELF"
    if [ -s "$BUNDLE_ARM/libse64bodyoverlay.so" ]; then
      "$STRIP" -o "$WORK/jnilibs/arm64-v8a/libse64bodybaseline.so" "$BUNDLE_ARM/libse64bodybundle.so"
      "$STRIP" -o "$WORK/jnilibs/arm64-v8a/libse64bodybundle.so" "$BUNDLE_ARM/libse64bodyoverlay.so"
    else
      "$STRIP" -o "$WORK/jnilibs/arm64-v8a/libse64bodybundle.so" "$BUNDLE_ARM/libse64bodybundle.so"
    fi
  fi

  echo "=== [7c/8] Lifting & Compiling ARM64 Native Tier (libse64native.so) ==="
  NTSRC="$WORK/ntsrc"
  NTARM="$WORK/ntarm"
  if [ -s "$WORK/jnilibs/arm64-v8a/libse64native.so" ] && [ -s "$NTSRC/report.json" ]; then
    NT_SEEDS="$("$PY" -c 'import json,sys; print(int(json.load(open(sys.argv[1])).get("leaf_targets",{}).get("data_seeds",0)))' "$NTSRC/report.json" 2>/dev/null || echo 0)"
    if [ "${NT_SEEDS:-0}" -eq 0 ]; then
      echo "NOTE: Upgrading Stage 7c Native Tier to include --data-code-pointers and --lea-code-pointers..."
      rm -rf "$NTSRC" "$NTARM" "$WORK/jnilibs/arm64-v8a/libse64native.so"
    fi
  fi
  if [ ! -s "$WORK/jnilibs/arm64-v8a/libse64native.so" ]; then
    mkdir -p "$NTSRC" "$NTARM"
    "$PY" "$ENG/native_tier64.py" \
      --image "$GOG/SkyrimSE.exe" \
      --out "$NTSRC" \
      --targets all \
      --direct-imports \
      --tso ldapr-stlr-class \
      --vector-fp --vector-int --leaf-targets \
      --data-code-pointers --lea-code-pointers \
      --flags-passthrough --test-mem-flags --rep-string-flags \
      --switch-heuristic --switch-lea-base --itail-fast --call-check-split \
      --inline-leaves 12 --abi-v2-pub --abi-v2 --bridge-direct \
      --engfixes --ctdfixes \
      --jobs "$JOBS"

    NT_CDIR="$NTSRC/src"
    NT_F="--target=aarch64-linux-android33 -O2 -fPIC -fvisibility=hidden -ffp-contract=off -fno-strict-aliasing -march=armv8.2-a+lse+rcpc -I$NT_CDIR -I$ENG -DSE64_TAIL_TRAMPOLINE=1"
    NT_F2="--target=aarch64-linux-android33 -O2 -fPIC -fvisibility=hidden -ffp-contract=off -march=armv8.2-a+lse+rcpc -I$NT_CDIR -I$ENG -DSE64_TAIL_TRAMPOLINE=1"
    ls "$NT_CDIR"/nt_unit_*.c | xargs -P "$COMPILE_JOBS" -I{} sh -c \
      'b=$(basename "{}" .c); o="'"$NTARM"'/$b.o"; [ -s "$o" ] && [ "$o" -nt "{}" ] && exit 0; '"$CC $NT_F"' -Wno-unused-label -Wno-unused-variable -Wno-unused-but-set-variable -Wno-unused-function -c "{}" -o "$o"'
    "$CC" $NT_F2 -c "$ENG/native_tier_rt64.c" -o "$NTARM/rt.o"
    "$CC" $NT_F2 -fvisibility=default -c "$NT_CDIR/nt_table.c" -o "$NTARM/table.o"
    "$CC" $NT_F2 -I"$ENG/third_party/softfloat/source/include" -c "$ENG/fp_softfloat.c" -o "$NTARM/fp.o"
    EXTRA_OBJS=""
    for cfile in "$NT_CDIR"/*.c; do
      b="$(basename "$cfile" .c)"
      case "$b" in nt_table|nt_frag|nt_unit_*) continue ;; esac
      "$CC" $NT_F2 -fvisibility=default -c "$cfile" -o "$NTARM/x_$b.o"
      EXTRA_OBJS="$EXTRA_OBJS $NTARM/x_$b.o"
    done
    # shellcheck disable=SC2086
    "$CC" --target=aarch64-linux-android33 -shared -fuse-ld=lld \
      -Wl,-z,max-page-size=16384 -Wl,--exclude-libs,ALL -Wl,-soname,libse64native.so \
      -o "$NTARM/libse64native.so" "$NTARM"/nt_unit_*.o "$NTARM/rt.o" "$NTARM/table.o" $EXTRA_OBJS "$NTARM/fp.o" \
      "$WORK/softfloat-arm64.a" -lm
    "$PY" "$ENG/dso_tls_audit64.py" --dso "$NTARM/libse64native.so" --readelf "$READELF"
    "$STRIP" -o "$WORK/jnilibs/arm64-v8a/libse64native.so" "$NTARM/libse64native.so"
  fi
  fi

  # Also bundle the 5 MiB clean-room Cranelift JIT fallback (libse64jit.so) in Expert mode
  # so any rare unharvested jump-table / leaf / error-path target (e.g. 0x140d01e68 when AE
  # Creation Club ESMs are not installed) compiles on the fly instead of stopping with SE_TARGET.
  if [ -f "$ENG/jit/Cargo.toml" ] && [ ! -s "$WORK/jnilibs/arm64-v8a/libse64jit.so" ]; then
    JIT_TARGET="${SE64_JIT_TARGET_DIR:-$WORK/jit-target-arm64}"
    JIT_CARGO_HOME="${SE64_JIT_CARGO_HOME:-$CARGO_HOME}"
    mkdir -p "$JIT_TARGET"
    if CARGO_HOME="$JIT_CARGO_HOME" \
       CARGO_TARGET_DIR="$JIT_TARGET" \
       CARGO_TARGET_AARCH64_LINUX_ANDROID_LINKER="$CC" \
       ANDROID_NDK_BIN="$HOST_BIN" \
       RUSTFLAGS="-C link-arg=-Wl,-z,max-page-size=16384" \
         cargo build --release --locked --offline --target aarch64-linux-android \
           --manifest-path "$ENG/jit/Cargo.toml"; then
      "$STRIP" --strip-unneeded \
        -o "$WORK/jnilibs/arm64-v8a/libse64jit.so" \
        "$JIT_TARGET/aarch64-linux-android/release/libse64jit.so"
      "$PY" "$ENG/dso_tls_audit64.py" --dso "$WORK/jnilibs/arm64-v8a/libse64jit.so" --readelf "$READELF"
      echo "OK: Built Expert AOT safety-net JIT fallback (libse64jit.so)"
    else
      echo "NOTE: Skipping optional libse64jit.so fallback (pull latest builder image to enable)."
    fi
  fi

  echo "=== [7d/8] Original XAPO Reverb (if XAudio2_7.dll present) + Driver + libmain.so ==="
  REVERB_DIR="$WORK/reverb"
  mkdir -p "$REVERB_DIR"
  XAUDIO_DLL="$REDIST_DIR/XAudio2_7.dll"
  if [ -s "$XAUDIO_DLL" ] && [ "$(sha256sum "$XAUDIO_DLL" | awk '{print $1}')" = "$PINNED_XAUDIO_SHA256" ]; then
    if [ ! -s "$REVERB_DIR/lifted-tls.c" ]; then
      cp -f "$XAUDIO_DLL" "$REVERB_DIR/XAudio2_7.dll"
      "$PY" "$ENG/oracle_xapo_redist64.py" "$REVERB_DIR"
      SE64_PRIVATE_OUT="$REVERB_DIR" "$PY" "$ENG/lift_xapo_redist64.py" \
        --dll "$XAUDIO_DLL" \
        --seeds "$REVERB_DIR/executed-functions.json" \
        --output "$REVERB_DIR/lifted.c"
      "$PY" "$ENG/reverb_tls64.py" "$ENG" "$REVERB_DIR/lifted.c" "$REVERB_DIR"
    fi
    export SE64_REVERB_LIFTED_C="$REVERB_DIR/lifted-tls.c"
    export SE64_REVERB_LIFTED_CFLAGS="-DSE64_FAST_REGION_HIT64 -DSE64_CACHED_TLS_INLINE_OBSERVERS64"
  else
    echo "NOTE: Optional XAudio2_7.dll not found in /gog; building without lifted reverb (set SE64_REVERB_PROFILE=approximate at runtime)."
  fi

  # Apply full driver patch chain on top of baseline-driver.c
  DRV_STAGE="$WORK/driver-stage"
  mkdir -p "$DRV_STAGE/inputs" "$DRV_STAGE/lib"
  cp -a "$PREFIX_DIR/." "$DRV_STAGE/"
  # work/prefix is generated once and keeps the engine headers of that time: take the current
  # ones, and rebuild the prefix object whenever they differ from what it was built with.
  for h in runtime.h thread64.h abi.h platform_posix.h crt.h win64.h; do
    if [ -e "$DRV_STAGE/$h" ]; then cp -f "$ENG/$h" "$DRV_STAGE/$h"; fi
  done
  PREFIX_HDR_SHA="$(cd "$DRV_STAGE" && { cat runtime.h thread64.h abi.h platform_posix.h crt.h win64.h 2>/dev/null || true; } | sha256sum | cut -d' ' -f1)"
  if [ "$(cat "$DRV_STAGE/inputs/translated-current-arm64.o.hdr" 2>/dev/null)" != "$PREFIX_HDR_SHA" ]; then
    rm -f "$DRV_STAGE/inputs/translated-current-arm64.o"
  fi
  cp -L "$WORK/jnilibs/arm64-v8a/"*.so "$DRV_STAGE/lib/"
  cp "$WORK/softfloat-arm64.a" "$DRV_STAGE/inputs/softfloat.a"
  # Compile prefix translated.c (cached across reruns) & empty continuation object
  if [ ! -s "$DRV_STAGE/inputs/translated-current-arm64.o" ] || [ "$DRV_STAGE/translated.c" -nt "$DRV_STAGE/inputs/translated-current-arm64.o" ]; then
    "$CC" -std=gnu11 -O1 -ffp-contract=off -pthread -fPIC -march=armv8.2-a \
      -I"$ENG" -I"$DRV_STAGE" -c "$DRV_STAGE/translated.c" -o "$DRV_STAGE/inputs/translated-current-arm64.o"
    printf '%s\n' "$PREFIX_HDR_SHA" > "$DRV_STAGE/inputs/translated-current-arm64.o.hdr"
  fi
  printf '/* empty continuation unit */\n' > "$WORK/empty.c"
  "$CC" -std=gnu11 -O2 -fPIC -march=armv8.2-a -c "$WORK/empty.c" -o "$DRV_STAGE/inputs/empty-current-arm64.o"

  SE64_FRESH_PREFIX=1 SE64_DISPATCH_DIET=1 SE64_QUIET_PRELUDE=1 SE64_DIRECT_CALLS=1 \
  "$PY" - "$GOG/SkyrimSE.exe" "$DRV_STAGE" "$ENG" <<'PY'
import sys, subprocess
from pathlib import Path
exe, stage, eng = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
sys.path.insert(0, str(eng))
sys.path.insert(0, str(eng / "linux"))
from pe64 import Image
import prepare_pool_probe, eh_driver64, nt_driver_patch64, nt_import_fns64 as R
import d3dtf_driver_patch64, audiotf_driver_patch64, ntbridge_driver_patch64
import ptrfast_driver_patch64, qolfix_driver_patch64, jobspin_driver_patch64
import modload_driver_patch64, render_res_driver_patch64, ctdfixes_driver_patch64
import coop_client_driver_patch64, skse_driver_patch64

img = Image(exe)
thunks = R.thunks_from_image(str(exe))
(stage / "thunks.txt").write_text("".join(f"{t:x} {d} {n} {i:x}\n" for t, (d, n, i) in sorted(thunks.items())))
subprocess.run([sys.executable, str(eng / "ntdiag_names64.py"),
                "--thunks", str(stage / "thunks.txt"),
                "--out", str(stage / "nt_diag_names64.h")], check=True)
prepare_pool_probe.prepare(stage, img, [], main_continuation=True, parallel_all=True, parallel_hot=True)
text = (stage / "child-locale-driver.c").read_text()
text = nt_driver_patch64.patch(text)
(stage / "in_nt.c").write_text(text)
subprocess.run([sys.executable, str(eng / "nt_import_threads64.py"),
                "--driver", str(stage / "in_nt.c"), "--thunks", str(stage / "thunks.txt"),
                "--src", str(eng), "--out", str(stage)], check=True)
subprocess.run([sys.executable, str(eng / "nt_import_classify64.py"),
                "--in-tsv", str(stage / "import_threads.tsv"),
                "--out-tsv", str(stage / "classes.tsv"),
                "--summary", str(stage / "classes.json")], check=True)
text, _ = R.build(text, thunks, R.read_classes(str(stage / "classes.tsv")), ntdiag_stamp=True)
if not text.startswith('#include "region_gates64.h"'):
    text = '#include "region_gates64.h"\n' + text
for mod in (d3dtf_driver_patch64, audiotf_driver_patch64, ntbridge_driver_patch64,
            ptrfast_driver_patch64, qolfix_driver_patch64, jobspin_driver_patch64,
            modload_driver_patch64, ctdfixes_driver_patch64, coop_client_driver_patch64,
            skse_driver_patch64):
    fn = getattr(mod, "patch", None) or getattr(mod, "patch_driver", None)
    if fn is None:
        raise RuntimeError(f"No patch/patch_driver entrypoint in {mod.__name__}")
    try:
        res = fn(text)
    except ValueError as err:
        if "already patched" in str(err).lower():
            print(f"DRIVER_PATCH_SKIP (already present): {mod.__name__}", flush=True)
            continue
        raise
    text = res[0] if isinstance(res, tuple) else res
    print(f"DRIVER_PATCH_OK: {mod.__name__}", flush=True)
if render_res_driver_patch64.OLD_BLOCK in text:
    hdr = (eng / "prefs_window_profile64.h").read_text()
    if not hdr.endswith("\n"):
        hdr += "\n"
    text = text.replace(render_res_driver_patch64.OLD_BLOCK, hdr, 1)
(stage / "child-locale-driver.c").write_text(text)
PY

  # Build libse64_driver_exec.so + libmain.so (+ libse64_original_reverb.so if lifted)
  DRV_OUT="$WORK/current-driver"
  mkdir -p "$DRV_OUT"
  TRANSLATED_SHA="$(sha256sum "$DRV_STAGE/translated.c" | awk '{print $1}')"
  POOL_OBJ_SHA="$(sha256sum "$DRV_STAGE/inputs/translated-current-arm64.o" | awk '{print $1}')"
  CONT_OBJ_SHA="$(sha256sum "$DRV_STAGE/inputs/empty-current-arm64.o" | awk '{print $1}')"
  SE64_ANDROID_NDK="$NDK" \
  SE64_ANDROID_BUILD_PROFILE=sd8gen1 \
  SE64_ANDROID_LINKAGE=exec \
  SE64_REGION_INDEX=1 \
  SE64_MANAGED_IDENTITY_BUILD=1 \
  SE64_PRESENT_AHB_BUILD=1 \
  SE64_DRIVER_SOURCE="$DRV_STAGE" \
  SE64_ARMFULL="$DRV_STAGE" \
  SE64_POOL_OBJECT="$DRV_STAGE/inputs/translated-current-arm64.o" \
  SE64_TRANSLATED_OBJECT="$DRV_STAGE/inputs/empty-current-arm64.o" \
  SE64_TRANSLATED_SHA256="$TRANSLATED_SHA" \
  SE64_POOL_OBJECT_SHA256="$POOL_OBJ_SHA" \
  SE64_TRANSLATED_OBJECT_SHA256="$CONT_OBJ_SHA" \
  SE64_SOFTFLOAT_ARCHIVE="$WORK/softfloat-arm64.a" \
  SE64_FP_SOURCE="$ENG/fp_softfloat.c" \
  SE64_FP_CFLAGS="-DSE_FP_NATIVE_FAST" \
  SE64_DRIVER_EXTRA_CFLAGS="-DSE64_POSTPREFIX_SWAP_DEFAULT=1 -DSE64_EPOCH_APPEND64=1 -I$DRV_STAGE" \
  SE64_SDL_INCLUDE="/opt/upstream/dxvk-android/android/app/jni/SDL2/include" \
  SE64_FFMPEG_ARM64="$WORK/ffmpeg-arm64/install" \
  SE64_DRIVER_OUT="$DRV_OUT" \
    run_lf_sh "$ENG/android/build-driver-libmain.sh"

  # Driver gates: exports + no se_f_* leak + LRCPC2=0
  "$PY" "$ENG/driver_exports64.py" check --driver "$DRV_OUT/libse64_driver_exec.so" --nm "$NM"
  if "$READELF" --dyn-syms "$DRV_OUT/libse64_driver_exec.so" | grep -Eq "[[:space:]]se_f_[[:alnum:]_]+$"; then
    echo "ERROR: se_f_* symbol leaked into driver!" >&2; exit 2
  fi
  DR_BAD="$("$OBJDUMP" -d "$DRV_OUT/libse64_driver_exec.so" | grep -cE "\b(stlur|ldapur)[bhw]?\b" || true)"
  echo "LRCPC2_AUDIT: driver=$DR_BAD"
  test "$DR_BAD" -eq 0

  cp "$DRV_OUT/libse64_driver_exec.so" "$WORK/jnilibs/arm64-v8a/"
  cp "$DRV_OUT/libmain.so"             "$WORK/jnilibs/arm64-v8a/"
  if [ -s "$DRV_OUT/lib/libse64_original_reverb.so" ]; then
    cp "$DRV_OUT/lib/libse64_original_reverb.so" "$WORK/jnilibs/arm64-v8a/"
  fi
fi

# ------------------------------------------------------------------------------
# Stage 8: Android Java UI compilation + 16 KiB-aligned APK packaging & signing
# ------------------------------------------------------------------------------
if want_stage "java" || want_stage "apk" || [ "$STAGE" = "all" ]; then
  echo "=== [8/8] Compiling Android Java UI & Packaging Signed 16 KiB-Aligned APK ==="
  BT="$SDK/build-tools/34.0.0"
  JAR="$SDK/platforms/android-34/android.jar"
  APK_WORK="$WORK/apk-stage"
  rm -rf "$APK_WORK" && mkdir -p "$APK_WORK/classes" "$APK_WORK/dex"

  find "$ENG/android/app/src/main/java" -name '*.java' | sort > "$APK_WORK/sources.txt"
  echo "Compiling $(wc -l < "$APK_WORK/sources.txt") Java sources..."
  javac -source 11 -target 11 -encoding UTF-8 -nowarn -cp "$JAR" -d "$APK_WORK/classes" @"$APK_WORK/sources.txt"
  "$BT/d8" --release --min-api 29 --lib "$JAR" --output "$APK_WORK/dex" $(find "$APK_WORK/classes" -name '*.class')
  test -s "$APK_WORK/dex/classes.dex"
  echo "OK: classes.dex built ($(du -h "$APK_WORK/dex/classes.dex" | awk '{print $1}'))"

  if want_stage "apk" || [ "$STAGE" = "all" ]; then
    SE64_LLVM_NM="$NM" run_lf_sh "$ENG/android/check-jni-natives.sh" "$APK_WORK/classes" "$WORK/jnilibs/arm64-v8a"
    "$BT/aapt2" compile --dir "$ENG/android/app/src/main/res" -o "$APK_WORK/res.zip"
    "$BT/aapt2" link -o "$APK_WORK/base.apk" -I "$JAR" \
      "$APK_WORK/res.zip" \
      --manifest "$ENG/android/app/src/main/AndroidManifest.xml" \
      --min-sdk-version 29 --target-sdk-version 34 \
      --version-code "$VERSION_CODE" --version-name "$VERSION_NAME" \
      --auto-add-overlay

    "$PY" - "$APK_WORK/base.apk" "$APK_WORK/dex/classes.dex" "$WORK/jnilibs" "$APK_WORK/unsigned.apk" "$WORK/libse64_coop_sidecar.so" "$WORK/SE64Coop.esp" <<'PY'
import os, shutil, struct, sys, zipfile
base, dex, jnilibs, outp, sidecar, esp = sys.argv[1:7]
# Android apksigner / libziparchive support standard unsigned 32-bit ZIP up to 4 GiB - 2 B
# (0xFFFFFFFE), whereas Python's zipfile defaults ZIP64_LIMIT to 2 GiB - 1 B and appends a
# 20-byte ZIP64 extra field + ZIP64 EOCD that breaks 16 KiB .so alignment and apksigner!
zipfile.ZIP64_LIMIT = 0xFFFFFFFE
zin = zipfile.ZipFile(base)
zout = zipfile.ZipFile(outp, "w", zipfile.ZIP_STORED, allowZip64=False)

def aligned_extra(offset, filename, align):
    pos = offset + 30 + len(filename.encode("utf-8"))
    pad = (-pos) % align
    if pad and pad < 4:
        pad += align
    return struct.pack("<HH", 0xD935, pad - 4) + b"\0" * (pad - 4) if pad else b""

for it in zin.infolist():
    data = zin.read(it.filename)
    zi = zipfile.ZipInfo(it.filename, it.date_time)
    zi.external_attr = it.external_attr
    if it.filename in ("AndroidManifest.xml", "resources.arsc"):
        zi.compress_type = zipfile.ZIP_STORED
        zi.extra = aligned_extra(zout.fp.tell(), zi.filename, 4)
        zout.writestr(zi, data, zipfile.ZIP_STORED)
    else:
        zout.writestr(zi, data, zipfile.ZIP_DEFLATED)

zi = zipfile.ZipInfo("classes.dex")
zi.compress_type = zipfile.ZIP_DEFLATED
with open(dex, "rb") as f:
    zout.writestr(zi, f.read(), zipfile.ZIP_DEFLATED)

if os.path.isfile(esp):
    zi_esp = zipfile.ZipInfo("assets/SE64Coop.esp")
    zi_esp.compress_type = zipfile.ZIP_DEFLATED
    with open(esp, "rb") as f:
        zout.writestr(zi_esp, f.read(), zipfile.ZIP_DEFLATED)

libdir = os.path.join(jnilibs, "arm64-v8a")
libs = {n: os.path.join(libdir, n) for n in os.listdir(libdir) if n.endswith(".so")}
if os.path.isfile(sidecar):
    libs["libse64_coop_sidecar.so"] = sidecar

# Write smallest .so files first (largest bundle last) and stream in 4 MiB chunks
# to avoid a 1.7+ GiB Python RAM spike inside Docker Desktop / WSL2.
exec_libs = {"libse64_driver_exec.so", "libse64_coop_sidecar.so"}
ordered = sorted(libs.items(), key=lambda kv: (os.path.getsize(kv[1]), kv[0]))
for name, path in ordered:
    fsize = os.path.getsize(path)
    zi = zipfile.ZipInfo("lib/arm64-v8a/" + name)
    zi.compress_type = zipfile.ZIP_STORED
    zi.file_size = fsize
    zi.external_attr = (0o755 if name in exec_libs else 0o644) << 16
    zi.extra = aligned_extra(zout.fp.tell(), zi.filename, 16384)
    with zout.open(zi, "w", force_zip64=False) as dst, open(path, "rb") as src:
        shutil.copyfileobj(src, dst, 4 * 1024 * 1024)
zout.close()

with open(outp, "rb") as raw, zipfile.ZipFile(outp) as z:
    for it in z.infolist():
        if it.filename.endswith(".so"):
            assert it.compress_type == zipfile.ZIP_STORED
            raw.seek(it.header_offset)
            sig, _, _, _, _, _, _, _, _, fn_len, ex_len = struct.unpack("<IHHHHHIIIHH", raw.read(30))
            assert sig == 0x04034B50
            off = it.header_offset + 30 + fn_len + ex_len
            assert off % 16384 == 0, f"{it.filename} offset {off} not 16K aligned"
    print(f"APK_ZIP_OK: {len(z.infolist())} entries, all .so uncompressed & 16 KiB aligned")
PY

    KS="$WORK/debug.keystore"
    KEY_ALIAS="${SE64_KEY_ALIAS:-androiddebugkey}"
    KS_PASS="${SE64_KS_PASS:-pass:android}"
    KEY_PASS="${SE64_KEY_PASS:-pass:android}"
    if [ -s /keystore.jks ]; then
      KS="/keystore.jks"
    elif [ ! -s "$KS" ]; then
      keytool -genkeypair -keystore "$KS" -storepass android -keypass android \
        -alias androiddebugkey -dname "CN=SE64 Local Build,O=SE64,C=US" \
        -keyalg RSA -keysize 2048 -validity 10000 >/dev/null 2>&1
    fi
    if [ "$MODE" = "lazy" ]; then
      FINAL_APK="$OUT/skyrim-se64-android-lazy.apk"
    else
      FINAL_APK="$OUT/skyrim-se64-android.apk"
    fi
    "$BT/apksigner" sign --ks "$KS" --ks-key-alias "$KEY_ALIAS" \
      --ks-pass "$KS_PASS" --key-pass "$KEY_PASS" \
      --out "$FINAL_APK" "$APK_WORK/unsigned.apk"
    "$BT/apksigner" verify --print-certs --verbose "$FINAL_APK" > "$OUT/apksigner_verify.txt"
    "$BT/aapt2" dump badging "$FINAL_APK" | sed -n '1,3p'
    (cd "$OUT" && sha256sum "$(basename "$FINAL_APK")" > SHA256SUMS.txt)
    echo "SUCCESS: $FINAL_APK"
  fi
fi
