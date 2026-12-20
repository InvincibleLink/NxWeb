#!/bin/bash
# Build the BOTW wasm runtime. Usage: tools/build-botw-wasm.sh [modules...]
# Default: all three modules. Lifted C/objects use a lifter content revision.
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

# Keep compiler locks/generated symbol lists writable in managed workspaces.
# Seed from the installed SDK once; an explicit EM_CACHE remains authoritative.
if [ -z "${EM_CACHE:-}" ]; then
  export EM_CACHE="$ROOT/build/emscripten-cache"
  if [ ! -d "$EM_CACHE/sysroot" ]; then
    python3 - "${EMSDK:-${EMSDK_DIR:-$HOME/emsdk}}/upstream/emscripten/cache" "$EM_CACHE" <<'PY'
from pathlib import Path
import shutil, sys
source, destination = map(Path, sys.argv[1:])
destination.mkdir(parents=True, exist_ok=True)
if source.is_dir():
    shutil.copytree(source, destination, dirs_exist_ok=True,
                    ignore=shutil.ignore_patterns('*.lock'))
PY
  fi
fi

mkdir -p build/lift build/wasm build/obj build/botw-fs/raw build/botw-fs/native-reference/build-game-data-botw160
stage_build_input() {
  local src="$1" dst="$2"
  if [ "$src" -ef "$dst" ]; then return; fi
  if ln -f "$src" "$dst" 2>/dev/null; then return; fi
  # Restricted workspaces can read external assets without linking them.
  # Replace atomically: an existing destination may itself be a hard link.
  python3 - "$src" "$dst" <<'PY'
import os, shutil, sys, tempfile
src, dst = sys.argv[1:]
fd, temporary = tempfile.mkstemp(dir=os.path.dirname(dst), prefix='.stage-')
os.close(fd)
try:
    shutil.copyfile(src, temporary)
    os.replace(temporary, dst)
finally:
    if os.path.exists(temporary): os.unlink(temporary)
PY
}
stage_build_input data/botw160/raw/main.img build/botw-fs/raw/main.img
stage_build_input data/botw160/raw/sdk.img build/botw-fs/raw/sdk.img
stage_build_input data/botw160/raw/subsdk0.img build/botw-fs/raw/subsdk0.img
stage_build_input data/botw160/native-reference/build-game-data-botw160/runtime-tables.bin \
  build/botw-fs/native-reference/build-game-data-botw160/runtime-tables.bin

.venv/bin/python tools/extract_pack_overlay.py
python3 tools/make_romfs_index.py

# Isolate generated parts/objects by lifter identity. A generator change must
# never silently reuse old C, or require deleting another session's cache.
LIFT_REV=$(python3 - <<'PY'
from pathlib import Path
import hashlib
digest = hashlib.sha256()
for path in sorted(Path('tools/lifter').glob('*.py')) + [Path('tools/lifter/probes.json')]:
    digest.update(str(path).encode()); digest.update(path.read_bytes())
print(digest.hexdigest()[:16])
PY
)
LIFT_ROOT="build/lift/revisions/$LIFT_REV"
mkdir -p "$LIFT_ROOT"
echo "lifter revision $LIFT_REV (prior caches preserved)"
MANIFESTS=()
for m in "${MODULES[@]}"; do
  if [ ! -f "$LIFT_ROOT/$m/manifest.json" ]; then
    echo "lifting $m ..."
    .venv/bin/python tools/lifter/lift_nso.py --module "$m" --out-dir "$LIFT_ROOT/$m" --chunk-size 1000
  fi
  MANIFESTS+=(--manifest "$LIFT_ROOT/$m/manifest.json")
done

.venv/bin/python tools/lifter/make_dispatch.py "${MANIFESTS[@]}" --out "$LIFT_ROOT/dispatch.c"

PARTS=()
for m in "${MODULES[@]}"; do
  for p in "$LIFT_ROOT/$m"/part_*.c "$LIFT_ROOT/$m"/extras.c; do [ -f "$p" ] && PARTS+=("$p"); done
done
# Objects are derived from the current parts, so removed parts cannot linger.
COMPILE_FLAGS=(-I runtime/include "$OPT" -g0 -msimd128 -mtail-call -pthread -sSHARED_MEMORY=1)
TOOLCHAIN_INFO="$(command -v emcc)
$(emcc --version)"
OBJ_ROOT=$(python3 - "$LIFT_REV" "$TOOLCHAIN_INFO" "${EMCC_CFLAGS:-}" "${COMPILE_FLAGS[@]}" <<'PY'
from pathlib import Path
import hashlib, json, sys
configuration = {'toolchain': sys.argv[2], 'extra_flags': sys.argv[3], 'flags': sys.argv[4:]}
# Content identity also covers same-second edits and reverting a header to
# an earlier version; filesystem timestamp precision is not sufficient.
configuration['headers'] = {str(path): hashlib.sha256(path.read_bytes()).hexdigest()
                            for path in sorted(Path('runtime/include').rglob('*.h'))}
encoded = json.dumps(configuration, sort_keys=True, indent=2) + '\n'
revision = hashlib.sha256(encoded.encode()).hexdigest()[:16]
root = Path('build/obj/revisions') / sys.argv[1] / 'compile' / revision
root.mkdir(parents=True, exist_ok=True)
manifest = root / 'compile-config.json'
if manifest.exists():
    if manifest.read_text() != encoded:
        raise RuntimeError('compiler cache configuration mismatch')
else:
    manifest.write_text(encoded)
print(root)
PY
)
echo "compiler cache $OBJ_ROOT"
OBJS=()
STALE=()
for p in "${PARTS[@]}"; do
  o="$OBJ_ROOT/${p#"$LIFT_ROOT"/}"; o="${o%.c}.o"
  OBJS+=("$o")
  if [ ! -f "$o" ] || [ "$p" -nt "$o" ]; then
    STALE+=("$p")
  fi
done
echo "compiling ${#STALE[@]}/${#PARTS[@]} parts with $OPT (-P$JOBS) ..."
if [ ${#STALE[@]} -gt 0 ]; then
  printf '%s\n' "${STALE[@]}" | xargs -P "$JOBS" -I{} bash -c '
    p="$1"; object_root="$2"; lift_root="$3"; shift 3
    o="$object_root/${p#"$lift_root"/}"; o="${o%.c}.o"; mkdir -p "$(dirname "$o")"
    emcc "$@" -c "$p" -o "$o"
  ' _ {} "$OBJ_ROOT" "$LIFT_ROOT" "${COMPILE_FLAGS[@]}" 2>&1 | tee "$OBJ_ROOT/emcc.log"
fi

echo "linking ..."
emcc "${OBJS[@]}" "$LIFT_ROOT/dispatch.c" \
  runtime/src/thread_core.c runtime/src/mem.c runtime/src/loader.c runtime/src/ipc.c runtime/src/overrides.c runtime/src/romfs.c runtime/src/fs_hle.c runtime/src/vi_hle.c runtime/src/hid_hle.c runtime/src/nvn_hle.c runtime/src/account_hle.c runtime/src/main_wasm.c runtime/src/sha256.c \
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
  -sEXPORTED_FUNCTIONS=_nx_boot,_nx_boot_default,_nx_boot_async,_nx_boot_done_flag,_nx_status,_nx_guest_pc,_nx_get_x,_nx_set_x,_nx_frames,_nx_frame_waits,_nx_set_pad,_nx_guest_bt,_nx_guest_threads,_nx_guest_thread_snapshot,_nx_svc_hist_dump,_nx_nvn_presents,_nx_nvn_draws,_nx_nvn_clears,_nx_nvn_last_clear_rgba,_nx_nvn_last_clear,_nx_nvn_last_clear_mask,_nx_nvn_window_w,_nx_nvn_window_h,_nx_nvn_present_storage_lo,_nx_nvn_present_storage_hi,_nx_nvn_present_snapshot,_nx_nvn_present_crop,_nx_nvn_present_w,_nx_nvn_present_h,_nx_nvn_shader_sets,_nx_nvn_shader_set_addr,_nx_nvn_shader_set_cap,_nx_nvn_mem_addr,_nx_nvn_mem_size,_nx_nvn_trace_count,_nx_nvn_trace_addr,_nx_nvn_trace_cap,_nx_nvn_trace_size,_nx_nvn_proc_count,_nx_nvn_proc_addr,_nx_nvn_proc_size,_nx_nvn_draw_uniform_read,_nx_nvn_uniform_scratch,_nx_nvn_uniform_version,_nx_nvn_inline_failures,_nx_nvn_draw_count,_nx_nvn_draw_limit,_nx_nvn_draw_addr,_nx_nvn_draw_size,_nx_nvn_draw_slots,_nx_nvn_draw_color_state_off,_nx_nvn_draw_blend_state_off,_nx_nvn_draw_blend_states_off,_nx_nvn_stage_state,_nx_nvn_load_state,_nx_nvn_g2p,_nx_nvn_tex_desc,_nx_nvn_tex_scratch,_nx_nvn_tex_regs,_nx_nvn_tex_binds,_nx_nvn_tex_binds_nz,_nx_nvn_tex_init_ok,_nx_nvn_tex_init_missing,_nx_nvn_tex_init_nodims,_nx_nvn_tex_log_addr,_nx_nvn_tex_log_count,_nx_nvn_tex_log_size,_nx_nvn_tex_log_cap,_nx_nvn_tex_small_addr,_nx_nvn_tex_small_count,_nx_nvn_tex_small_size,_nx_nvn_tex_small_cap,_nx_nvn_tex_snap,_nx_nvn_tex_snap_count,_nx_nvn_smp_desc,_nx_nvn_smp_scratch,_nx_nvn_smp_regs,_nx_nvn_init_log_addr,_nx_nvn_init_log_count,_nx_nvn_init_log_size,_nx_nvn_init_log_cap,_nx_set_experiments,_nx_write_trace_config,_nx_write_trace_stack_offset,_nx_nvn_tex_write_addr,_nx_nvn_tex_write_count,_nx_nvn_tex_write_size,_nx_nvn_tex_write_version,_nx_nvn_tex_write_cap,_nx_nvn_tex_copy_addr,_nx_nvn_tex_copy_count,_nx_nvn_tex_copy_size,_nx_nvn_tex_copy_cap,_nx_nvn_tex_ptr_desc \
  -sEXPORTED_RUNTIME_METHODS=UTF8ToString,HEAPU8,HEAPU32,HEAPF32 \
  --preload-file build/botw-fs@/data \
  -o "build/wasm/botw_${MODULES[0]}.js"

echo "built: build/wasm/botw_${MODULES[0]}.js"
ls -lh build/wasm/
