#!/bin/bash
# Build the R0 spike wasm: SIMD + pthreads + large memory.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
# shellcheck disable=SC1091
source tools/env.sh
mkdir -p build/spike

emcc tests/spikes/spike.c \
  -O2 -msimd128 -pthread \
  -sSHARED_MEMORY=1 \
  -sPTHREAD_POOL_SIZE=4 \
  -sPTHREAD_POOL_SIZE_STRICT=0 \
  -sDEFAULT_PTHREAD_STACK_SIZE=1MB \
  -sSTACK_SIZE=1MB \
  -sALLOW_MEMORY_GROWTH=1 \
  -sINITIAL_MEMORY=512MB \
  -sMAXIMUM_MEMORY=4GB \
  -sMODULARIZE=1 \
  -sEXPORT_ES6=1 \
  -sEXPORT_NAME=createNxSpike \
  -sENVIRONMENT=web,worker \
  -sEXPORTED_FUNCTIONS=_spike_run,_spike_triangle_data,_spike_triangle_floats \
  -sEXPORTED_RUNTIME_METHODS=ccall,cwrap,UTF8ToString,HEAPF32 \
  -o build/spike/spike.js

echo "built: build/spike/spike.js / spike.wasm"
ls -lh build/spike/
