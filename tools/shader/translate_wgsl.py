#!/usr/bin/env python3
"""Translate Breath of the Wild shaders from a prepared shader inventory to WGSL.

The inventory (``inventory.json`` + ``shaders.bin``) is produced by the
MacNativeGames ``prepare_shader_seed.py`` and holds, per shader key, its stage
and the control/code bytes exactly as the game binds them. This tool feeds each
of them to the vendored Ryujinx translator (``totk_xlate``, SPIR-V output) and
converts the SPIR-V to WGSL with ``naga``, keeping the translator's reflection
next to the WGSL. The result is a shader cache keyed by the same SHA-256 the
runtime computes at ``nvnProgramSetShadersExt``.

The output contains game-derived data: it belongs in the work folder
(``build/shader-cache``), never in the repo.

usage: tools/shader/translate_wgsl.py [--inventory DIR] [--out DIR]
       [--translator PATH] [--keys KEY...|--startup|--limit N]
"""
from __future__ import annotations

import argparse
import json
import os
import shutil
import struct
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from transform_spirv import transform  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent.parent
DEFAULT_INVENTORY = ROOT / "data" / "botw160" / "native-reference" / "build-shader-seed"
DEFAULT_TRANSLATOR = Path("games/totk/"
                          "prebuilt/macos-arm64/totk_xlate")
STAGE_BY_INDEX = {0: "vs", 1: "ps", 5: "cs"}

# The same default bind state the seed's translation_request uses; the
# translator answers the shader's texture/attribute queries from it.
ANSWERS = dict(tex={}, img={}, attr={}, fout={})


def early_fragment_tests(stage: str, control: bytes) -> bool:
    size = struct.unpack_from("<I", control, 0x20)[0] if len(control) >= 0x24 else 0
    key_len = size if 0x7CC <= size < 0x880 else 0x880
    return stage == "ps" and key_len == 0x880 and len(control) > 0x718 and bool(control[0x718] & 1)


def shader_c1(control: bytes, code: bytes) -> bytes:
    """Return the shader package's static c1 constant segment."""
    c1, length = struct.unpack_from("<II", control, 0x700)
    return code[c1:length]


def job_for(key: str, stage: str, control: bytes, code: bytes, code_path: Path) -> dict:
    """The translator job for one shader, as the seed's translation_request builds it."""
    _c1, length = struct.unpack_from("<II", control, 0x700)
    if stage == "cs":
        code_path.write_bytes(code[0:length])
    else:
        code_path.write_bytes(code[0x30:length])
    job = dict(key=key, stage=stage, code=str(code_path.resolve()),
               c1=shader_c1(control, code).hex(), depth_minus_w=True, **ANSWERS)
    job["debug"] = False
    if stage == "cs":
        job["local"] = list(struct.unpack_from("<III", control, 0x748))
    if early_fragment_tests(stage, control):
        job["early_fragment_tests"] = True
    return job


def load_inventory(folder: Path):
    meta = json.loads((folder / "inventory.json").read_text())
    blob = (folder / "shaders.bin").read_bytes()
    return meta, blob


def select(meta: dict, keys: list[str] | None, startup: bool, limit: int | None,
           skip: int = 0) -> list[str]:
    table = meta["shaders"]
    if keys:
        missing = [k for k in keys if k not in table]
        if missing:
            raise SystemExit(f"unknown keys: {', '.join(missing[:4])}")
        return keys
    if startup:
        order = [k for k in meta.get("startup", []) if k in table]
    else:
        order = sorted(table)
    order = order[skip:]
    return order[:limit] if limit else order


def translate(translator: Path, jobs: list[dict], out_dir: Path) -> list[dict]:
    """Run the batch translator; returns its per-job .res.json documents."""
    out_dir.mkdir(parents=True, exist_ok=True)
    job_file = out_dir / "jobs.json"
    job_file.write_text(json.dumps(jobs))
    proc = subprocess.run([str(translator), str(job_file), str(out_dir)],
                          capture_output=True, text=True)
    if proc.stdout:
        sys.stdout.write(proc.stdout)
    if proc.stderr:
        sys.stderr.write(proc.stderr)
    # A batch exits nonzero when any single shader fails (the translator logs
    # the failing key and keeps going), so the per-job .res.json files are the
    # real result; don't discard the whole chunk over one bad shader.
    if proc.returncode:
        sys.stderr.write(f"translator exited {proc.returncode}; using per-job results\n")
    results = []
    for job in jobs:
        path = out_dir / f"{job['key']}.res.json"
        results.append(json.loads(path.read_text()) if path.is_file() else None)
    return results


def sanitize_spirv(path: Path) -> str | None:
    """Make the translator's SPIR-V acceptable to naga where the gap is cosmetic.

    Ryujinx marks the module SPV_EXT_fragment_shader_interlock whenever it
    translates image atomics, but only emits the interlock opcodes for a few
    shaders. naga rejects both the extension and the unused capability, so for
    the modules that never begin/end an interlock drop just those two
    declarations. Returns a reason when the shader really uses the interlock
    (WebGPU has no equivalent; the draw must be skipped).
    """
    data = path.read_bytes()
    if len(data) % 4:
        return "SPIR-V length not a multiple of 4"
    words = list(struct.unpack("<%dI" % (len(data) // 4), data))
    if not words or words[0] != 0x07230203:
        return "not SPIR-V"
    out, i, uses = words[:5], 5, False
    while i < len(words):
        n, op = words[i] >> 16, words[i] & 0xFFFF
        if n == 0:
            break
        if op in (5364, 5365):          # OpBeginInvocationInterlockEXT / OpEndInvocationInterlockEXT
            uses = True
        elif op == 10:                  # OpExtension: drop only the interlock one
            name = struct.pack("<%dI" % (n - 1), *words[i + 1:i + n]).split(b"\0")[0]
            if name != b"SPV_EXT_fragment_shader_interlock":
                out += words[i:i + n]
        elif op == 17 and words[i + 1] == 5378:  # Capability FragmentShaderPixelInterlockEXT
            pass
        else:
            out += words[i:i + n]
        i += n
    if uses:
        return "fragment shader interlock (no WebGPU equivalent)"
    path.write_bytes(struct.pack("<%dI" % len(out), *out))
    return None


def to_wgsl(out_dir: Path, keys: list[str], reports: dict[str, dict]) -> dict[str, str]:
    """naga: <key>.spv -> <key>.wgsl. Returns key -> failure message for the ones that did not convert."""
    failed: dict[str, str] = {}
    for key in keys:
        spv = out_dir / f"{key}.spv"
        wgsl = out_dir / f"{key}.wgsl"
        if not spv.is_file():
            failed[key] = "no SPIR-V"
            continue
        # Ryujinx's SPIR-V is not naga-readable as-is (combined images,
        # gl_PointSize/gl_PointCoord, image queries); rewrite it first.
        try:
            data, reports[key] = transform(spv.read_bytes())
            spv.write_bytes(data)
        except Exception as exc:
            failed[key] = f"spirv transform: {exc}"
            continue
        why = sanitize_spirv(spv)
        if why is None:
            proc = subprocess.run(["naga", str(spv), str(wgsl)], capture_output=True, text=True)
            if proc.returncode:
                lines = (proc.stderr or proc.stdout).strip().splitlines()
                why = next((ln for ln in reversed(lines) if ln and "[WARN" not in ln), f"naga {proc.returncode}")
        if why is not None:
            failed[key] = why
            wgsl.unlink(missing_ok=True)
    return failed


def reflect_cbuf_slots(resources: list[dict], reflection: dict) -> list[dict]:
    """Keep Maxwell banks through SPIR-V binding renumbering.

    The translator assigns bindings independently of Maxwell constant-buffer
    slots. NVN user uniform index i lives in bank i+3 (banks 0..2 are driver
    state); binding numbers and a buffer's rank cannot recover that index.
    """
    slots = {b["binding"]: b["slot"] for b in reflection.get("cbufs", [])}
    textures = {t["binding"]: t for t in reflection.get("textures", [])}
    out = []
    for resource in resources:
        r = {k: v for k, v in resource.items() if k not in
             {"cbuf_slot", "texture_slot", "texture_handle", "texture_cbuf_slot", "texture_type"}}
        if r.get("kind") != "sampler" and r.get("old_binding") in slots:
            r["cbuf_slot"] = slots[r["old_binding"]]
        if r.get("kind") != "sampler" and r.get("old_binding") in textures:
            t = textures[r["old_binding"]]
            r["texture_handle"] = t["handle"]
            r["texture_cbuf_slot"] = t["cbuf_slot"]
            r["texture_type"] = t["type"]
            slot = texture_slot(t["handle"], t["cbuf_slot"])
            if slot is not None:
                r["texture_slot"] = slot
        out.append(r)
    return out


def texture_slot(handle: int, cbuf_slot: int) -> int | None:
    """Decode the reference translator's TexSlot, not resource binding order.

    TextureHandle packs a 14-bit word offset in its low bits. NVN c2's
    combined table starts at byte 0x20, separate textures at 0x168.
    """
    if cbuf_slot >= 0 and (cbuf_slot & 0xffff) != 2:
        return None
    offset = (handle & 0x3fff) * 4
    if 0x168 <= offset < 0x568 and (offset - 0x168) % 8 == 0:
        return (offset - 0x168) // 8
    if 0x20 <= offset < 0x120 and (offset - 0x20) % 8 == 0:
        return (offset - 0x20) // 8
    return None


def refresh_c1(manifest: dict, meta: dict, blob: bytes) -> int:
    """Attach each cached shader's static c1 segment from the inventory."""
    changed = 0
    for key, entry in manifest.get("shaders", {}).items():
        item = meta.get("shaders", {}).get(key)
        if not item:
            continue
        stage, _source, c, cn, d, dn = item
        if stage not in ("vs", "ps", "cs"):
            continue
        value = shader_c1(blob[c:c + cn], blob[d:d + dn]).hex()
        if value:
            if entry.get("c1") != value:
                entry["c1"] = value
                changed += 1
        elif "c1" in entry:
            del entry["c1"]
            changed += 1
    return changed


def refresh_cbuf_slots(manifest: dict, folder: Path) -> int:
    """Upgrade resumed caches from saved reflection, without retranslation."""
    changed = 0
    for entry in manifest.get("shaders", {}).values():
        path = folder / entry["res"]
        reflection = json.loads(path.read_text())
        resources = reflect_cbuf_slots(entry.get("resources", []), reflection)
        if resources != entry.get("resources", []):
            entry["resources"] = resources
            changed += 1
    return changed


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--inventory", type=Path, default=DEFAULT_INVENTORY)
    ap.add_argument("--out", type=Path, default=ROOT / "build" / "shader-cache")
    ap.add_argument("--translator", type=Path, default=DEFAULT_TRANSLATOR)
    ap.add_argument("--keys", nargs="*")
    ap.add_argument("--startup", action="store_true")
    ap.add_argument("--limit", type=int)
    ap.add_argument("--skip", type=int, default=0, help="skip this many selected keys (chunked/resumed runs)")
    ap.add_argument("--keep-jobs", action="store_true")
    ap.add_argument("--refresh-reflection", action="store_true",
                    help="update existing manifest cbuf slots only; no inventory or translator needed")
    ap.add_argument("--refresh-c1", action="store_true",
                    help="attach static c1 shader constants from the inventory; no translator needed")
    args = ap.parse_args()

    if args.refresh_reflection:
        path = args.out / "manifest.json"
        manifest = json.loads(path.read_text())
        changed = refresh_cbuf_slots(manifest, args.out)
        path.write_text(json.dumps(manifest, indent=1))
        print(f"refreshed cbuf slots: {changed}/{len(manifest['shaders'])} shaders")
        return 0

    folder = args.inventory if (args.inventory / "inventory.json").is_file() else args.inventory / "botw160.inventory"
    meta, blob = load_inventory(folder)
    if args.refresh_c1:
        path = args.out / "manifest.json"
        manifest = json.loads(path.read_text())
        changed = refresh_c1(manifest, meta, blob)
        path.write_text(json.dumps(manifest, indent=1))
        print(f"refreshed c1 constants: {changed}/{len(manifest['shaders'])} shaders")
        return 0
    keys = select(meta, args.keys, args.startup, args.limit, args.skip)
    # Chunked/resumed runs: keep what earlier runs already converted, both to
    # avoid repeating the translator and so a killed long run loses nothing.
    manifest = {"schema": 1, "generator": "tools/shader/translate_wgsl.py",
                "translator": str(args.translator), "shaders": {}}
    manifest_path = args.out / "manifest.json"
    if manifest_path.is_file():
        try:
            old = json.loads(manifest_path.read_text())
        except ValueError:
            old = {}
        if old.get("schema") == 1 and old.get("generator", "").startswith("tools/shader/translate_wgsl.py"):
            manifest["shaders"] = old.get("shaders", {})
    refreshed = refresh_cbuf_slots(manifest, args.out)
    if refreshed:
        manifest_path.write_text(json.dumps(manifest, indent=1))
    done = {k for k, e in manifest["shaders"].items() if (args.out / e["wgsl"]).is_file()}
    resumed = sum(1 for k in keys if k in done)
    keys = [k for k in keys if k not in done]
    print(f"{len(keys)} shaders from {folder} ({resumed} already converted)")

    jobs, stages, c1_hex = [], {}, {}
    jobs_dir = args.out / "_jobs"
    shutil.rmtree(jobs_dir, ignore_errors=True)
    jobs_dir.mkdir(parents=True)
    for key in keys:
        stage, _source, c, cn, d, dn = meta["shaders"][key]
        if stage not in ("vs", "ps", "cs"):
            continue
        control, code = blob[c:c + cn], blob[d:d + dn]
        stages[key] = stage
        job = job_for(key, stage, control, code, jobs_dir / f"{key}.bin")
        if job["c1"]:
            c1_hex[key] = job["c1"]
        jobs.append(job)

    if not jobs:
        print("nothing to do")
        return 0 if manifest["shaders"] else 1
    results = translate(args.translator, jobs, args.out)
    ok = [job["key"] for job, res in zip(jobs, results) if res is not None]
    bad = {job["key"]: "translator wrote no .res.json" for job, res in zip(jobs, results) if res is None}
    print(f"translated {len(ok)}/{len(jobs)}")
    reports: dict[str, dict] = {}
    bad.update(to_wgsl(args.out, ok, reports))

    for key in ok:
        if key in bad:
            continue
        res = json.loads((args.out / f"{key}.res.json").read_text())
        rep = reports.get(key, {})
        # old NVN binding -> binding of the sampler the transform created for
        # the combined image at that binding (WebGPU needs separate bindings)
        sampler_of = {}
        for vid, added in rep.get("added_bindings", {}).items():
            image = next((r for r in rep.get("resources", []) if str(r["var"]) == vid), None)
            if image is not None:
                sampler_of[str(image["old_binding"])] = added["binding"]
        manifest["shaders"][key] = {"stage": stages[key], "wgsl": f"{key}.wgsl",
                                    "res": f"{key}.res.json",
                                    "textures": len(res.get("textures", [])),
                                    "images": len(res.get("images", [])),
                                    "cbufs": len(res.get("cbufs", [])),
                                    "sbufs": len(res.get("sbufs", [])),
                                    "samplers": sampler_of,
                                    "resources": reflect_cbuf_slots(rep.get("resources", []), res)}
        if key in c1_hex:
            manifest["shaders"][key]["c1"] = c1_hex[key]
    manifest_path.write_text(json.dumps(manifest, indent=1))
    if not args.keep_jobs:
        shutil.rmtree(jobs_dir, ignore_errors=True)
    failed_path = args.out / "failed.json"
    old_bad = {}
    if failed_path.is_file():
        try:
            old_bad = json.loads(failed_path.read_text())
        except ValueError:
            old_bad = {}
    bad = {**{k: v for k, v in old_bad.items() if k not in manifest["shaders"]},
           **bad}
    if bad:
        failed_path.write_text(json.dumps(bad, indent=1))
        print(f"failed {len(bad)}:")
        for key, why in list(bad.items())[:10]:
            print(f"  {key} {stages.get(key, '?')}: {why}")
    else:
        failed_path.unlink(missing_ok=True)
    print(f"WGSL: {len(manifest['shaders'])}, output {args.out}")
    return 0 if manifest["shaders"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
