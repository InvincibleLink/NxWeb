#!/bin/bash
# Build the BOTW wasm runtime. Usage: tools/build-botw-wasm.sh [modules...]
# Default: all three modules. Lifted C is cached under build/lift/<module>/.
# Parts are compiled to objects in parallel, then linked once.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
# shellcheck disable=SC1091
source tools/env.sh >/dev/null 2>&1
OPT="${OPT:--O0}"
JOBS="${JOBS:-6}"
MODULES=("$@")
if [ ${#MODULES[@]} -eq 0 ]; then MODULES=(main sdk subsdk0); fi

mkdir -p build/lift build/wasm build/obj build/botw-fs/raw build/botw-fs/native-reference/build-game-data-botw160
ln -f data/botw160/raw/main.img build/botw-fs/raw/main.img
ln -f data/botw160/raw/sdk.img build/botw-fs/raw/sdk.img
ln -f data/botw160/raw/subsdk0.img build/botw-fs/raw/subsdk0.img
ln -f data/botw160/native-reference/build-game-data-botw160/runtime-tables.bin \
  build/botw-fs/native-reference/build-game-data-botw160/runtime-tables.bin

.venv/bin/python tools/extract_pack_overlay.py
python3 tools/make_romfs_index.py

MANIFESTS=()
for m in "${MODULES[@]}"; do
  if [ ! -f "build/lift/$m/manifest.json" ]; then
    echo "lifting $m ..."
    .venv/bin/python tools/lifter/lift_nso.py --module "$m" --out-dir "build/lift/$m" --chunk-size 1000
  fi
  MANIFESTS+=(--manifest "build/lift/$m/manifest.json")
done

.venv/bin/python tools/lifter/make_dispatch.py "${MANIFESTS[@]}" --out build/lift/dispatch.c

PARTS=()
for m in "${MODULES[@]}"; do
  for p in build/lift/"$m"/part_*.c build/lift/"$m"/extras.c; do [ -f "$p" ] && PARTS+=("$p"); done
done
# Objects are derived from the current parts, so removed parts cannot linger.
OBJS=()
STALE=()
for p in "${PARTS[@]}"; do
  o="build/obj/${p#build/lift/}"; o="${o%.c}.o"
  OBJS+=("$o")
  if [ ! -f "$o" ] || [ "$p" -nt "$o" ] || [ runtime/include/cpu.h -nt "$o" ] || [ runtime/include/nx_ops.h -nt "$o" ]; then
    STALE+=("$p")
  fi
done
echo "compiling ${#STALE[@]}/${#PARTS[@]} parts with $OPT (-P$JOBS) ..."
if [ ${#STALE[@]} -gt 0 ]; then
  printf '%s\n' "${STALE[@]}" | xargs -P "$JOBS" -I{} bash -c '
    p="$1"; o="build/obj/${p#build/lift/}"; o="${o%.c}.o"; mkdir -p "$(dirname "$o")"
    emcc -I runtime/include '"$OPT"' -g0 -msimd128 -mtail-call -pthread -sSHARED_MEMORY=1 -c "$p" -o "$o"
  ' _ {} 2>&1 | tee build/lift/emcc.log
fi

echo "linking ..."
emcc "${OBJS[@]}" build/lift/dispatch.c \
  runtime/src/mem.c runtime/src/loader.c runtime/src/ipc.c runtime/src/overrides.c runtime/src/romfs.c runtime/src/fs_hle.c runtime/src/vi_hle.c runtime/src/hid_hle.c runtime/src/nvn_hle.c runtime/src/account_hle.c runtime/src/main_wasm.c \
  -I runtime/include "$OPT" -g0 -msimd128 -mtail-call -pthread \
  -sSHARED_MEMORY=1 \
  -sPTHREAD_POOL_SIZE=16 \
  -sPTHREAD_POOL_SIZE_STRICT=0 \
  -sDEFAULT_PTHREAD_STACK_SIZE=1MB \
  -sSTACK_SIZE=16MB \
  -sALLOW_MEMORY_GROWTH=1 \
  -sINITIAL_MEMORY=512MB \
  -sMAXIMUM_MEMORY=4GB \
  -sMODULARIZE=1 \
  -sEXPORT_ES6=1 \
  -sEXPORT_NAME=createNxBotw \
  -sENVIRONMENT=web,worker \
  -sFORCE_FILESYSTEM=1 \
  -sEXPORTED_FUNCTIONS=_nx_boot,_nx_boot_default,_nx_boot_async,_nx_boot_done_flag,_nx_status,_nx_guest_pc,_nx_get_x,_nx_set_x \
  -sEXPORTED_RUNTIME_METHODS=UTF8ToString \
  --preload-file build/botw-fs@/data \
  -o "build/wasm/botw_${MODULES[0]}.js"

echo "built: build/wasm/botw_${MODULES[0]}.js"
ls -lh build/wasm/
