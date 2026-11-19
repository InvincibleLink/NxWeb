#!/bin/bash
# Build the lifted fixture as wasm and run it under Node/Chrome.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
# shellcheck disable=SC1091
source tools/env.sh >/dev/null 2>&1
mkdir -p build/guest build/wasm

clang --target=aarch64-linux-gnu -O1 -ffreestanding -fno-stack-protector -fno-pic \
  -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-math-errno \
  -c tests/guest/arith.c -o build/guest/arith.o
.venv/bin/python tools/lifter/lift_elf.py build/guest/arith.o \
  --out build/guest/arith_lift.c --manifest build/guest/arith_manifest.json >/dev/null
.venv/bin/python tools/lifter/make_guest_wasm.py \
  --manifest build/guest/arith_manifest.json --out build/guest/arith_wrapper.c

emcc build/guest/arith_lift.c build/guest/arith_wrapper.c runtime/src/mem.c \
  -I runtime/include -O1 \
  -sMODULARIZE=1 -sEXPORT_ES6=1 -sEXPORT_NAME=createNxGuest \
  -sENVIRONMENT=web \
  -sEXPORTED_FUNCTIONS=_nx_selftest,_nx_selftest_json \
  -sEXPORTED_RUNTIME_METHODS=UTF8ToString \
  -o build/wasm/guest.js
echo "built build/wasm/guest.js / guest.wasm"
ls -lh build/wasm/
