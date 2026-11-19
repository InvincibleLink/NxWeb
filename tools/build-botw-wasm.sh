#!/bin/bash
# Build the BOTW wasm runtime. Usage: tools/build-botw-wasm.sh [modules...]
# Default: all three modules. Lift output is cached under build/lift/<module>/.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
# shellcheck disable=SC1091
source tools/env.sh >/dev/null 2>&1
OPT="${OPT:--O0}"
MODULES=("$@")
if [ ${#MODULES[@]} -eq 0 ]; then MODULES=(main sdk subsdk0); fi

mkdir -p build/lift build/wasm build/botw-fs/raw build/botw-fs/native-reference/build-game-data-botw160
ln -f data/botw160/raw/main.img build/botw-fs/raw/main.img
ln -f data/botw160/raw/sdk.img build/botw-fs/raw/sdk.img
ln -f data/botw160/raw/subsdk0.img build/botw-fs/raw/subsdk0.img
ln -f data/botw160/native-reference/build-game-data-botw160/runtime-tables.bin \
  build/botw-fs/native-reference/build-game-data-botw160/runtime-tables.bin

MANIFESTS=()
PARTS=()
for m in "${MODULES[@]}"; do
  if [ ! -f "build/lift/$m/manifest.json" ]; then
    echo "lifting $m ..."
    .venv/bin/python tools/lifter/lift_nso.py --module "$m" --out-dir "build/lift/$m" --chunk-size 1000
  fi
  MANIFESTS+=(--manifest "build/lift/$m/manifest.json")
  while IFS= read -r p; do PARTS+=("$p"); done < <(ls build/lift/"$m"/part_*.c)
done

.venv/bin/python tools/lifter/make_dispatch.py "${MANIFESTS[@]}" --out build/lift/dispatch.c

echo "compiling ${#PARTS[@]} parts with $OPT ..."
emcc "${PARTS[@]}" build/lift/dispatch.c \
  runtime/src/mem.c runtime/src/loader.c runtime/src/main_wasm.c \
  -I runtime/include "$OPT" -g -msimd128 -pthread \
  -sSHARED_MEMORY=1 \
  -sPTHREAD_POOL_SIZE=16 \
  -sPTHREAD_POOL_SIZE_STRICT=0 \
  -sDEFAULT_PTHREAD_STACK_SIZE=1MB \
  -sSTACK_SIZE=4MB \
  -sALLOW_MEMORY_GROWTH=1 \
  -sINITIAL_MEMORY=512MB \
  -sMAXIMUM_MEMORY=4GB \
  -sMODULARIZE=1 \
  -sEXPORT_ES6=1 \
  -sEXPORT_NAME=createNxBotw \
  -sENVIRONMENT=web,worker \
  -sFORCE_FILESYSTEM=1 \
  -sEXPORTED_FUNCTIONS=_nx_boot,_nx_boot_default,_nx_status,_nx_guest_pc,_nx_get_x,_nx_set_x \
  -sEXPORTED_RUNTIME_METHODS=UTF8ToString \
  --preload-file build/botw-fs@/data \
  -o "build/wasm/botw_${MODULES[0]}.js" 2>&1 | tee build/lift/emcc.log

echo "built: build/wasm/botw_${MODULES[0]}.js"
ls -lh build/wasm/
