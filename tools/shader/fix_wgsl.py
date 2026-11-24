#!/usr/bin/env python3
"""Repair WGSL the offline naga translation emits that Chrome's Tint rejects.

naga validates its own WGSL, but WebGPU's front-end adds rules naga does not
enforce. The two classes this tool fixes:

* uniform control flow: implicit-derivative samples (``textureSample``,
  ``textureSampleCompare``, ``textureSampleBias``) are rejected when reachable
  from non-uniform control flow. The explicit-level variants are allowed there;
  using level 0 is the conventional approximation.
* const-evaluated overflow: ``log2(0)``, ``log(0)`` and ``inverseSqrt(0)``
  evaluate to infinities, and f32 literals written as the shortest decimal of
  FLT_MAX (``3.4028235e38``) round above the maximum. Both are replaced with
  the nearest finite value.

The tool is only applied to shaders the browser sweep reports failing, so
shaders that already compile keep their exact translation.

usage: tools/shader/fix_wgsl.py --cache build/shader-cache --report /tmp/tint.json
                                   [--keys K...] [--dry-run]
"""
from __future__ import annotations

import argparse
import json
import re
from pathlib import Path

FLT_MAX_DEC = "3.4028233e38"

TEXTURE_VAR = re.compile(r"\bvar(?:<[^>]*>)?\s+(\w+)\s*:\s*(texture_[A-Za-z0-9_<>]*)")

# Sampling calls whose implicit derivatives Tint requires uniform control flow,
# and how many arguments precede the level argument for a non-array texture.
SAMPLE_LEVEL = {
    "textureSample": ("textureSampleLevel", 0),          # level after coords[/idx]
    "textureSampleCompare": ("textureSampleCompareLevel", 0),  # level after depth_ref
    "textureSampleBias": ("textureSampleLevel", 0),      # bias is replaced by level 0
}

CONST_FIXES = [
    ("log2(0f)", "-" + FLT_MAX_DEC + "f"),
    ("log2(0.0f)", "-" + FLT_MAX_DEC + "f"),
    ("log2(-0f)", "-" + FLT_MAX_DEC + "f"),
    ("log(0f)", "-" + FLT_MAX_DEC + "f"),
    ("log(0.0f)", "-" + FLT_MAX_DEC + "f"),
    ("inverseSqrt(0f)", FLT_MAX_DEC + "f"),
    ("inverseSqrt(0.0f)", FLT_MAX_DEC + "f"),
    ("340282350000000000000000000000000000000f", FLT_MAX_DEC + "f"),
    ("-340282350000000000000000000000000000000f", "-" + FLT_MAX_DEC + "f"),
]


def split_args(s):
    """Top-level comma split of a WGSL argument list."""
    parts, depth, start = [], 0, 0
    for i, ch in enumerate(s):
        if ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
        elif ch == "," and depth == 0:
            parts.append(s[start:i].strip())
            start = i + 1
    tail = s[start:].strip()
    if tail or parts:
        parts.append(tail)
    return parts


def find_call(code, name, pos=0):
    """Yield (start, open_paren, close_paren) for each `name(` call."""
    n = len(name)
    while True:
        i = code.find(name + "(", pos)
        if i < 0:
            return
        # reject identifiers that merely end with this name
        if i and (code[i - 1].isalnum() or code[i - 1] == "_"):
            pos = i + n
            continue
        depth, j = 0, i + n
        while j < len(code):
            if code[j] == "(":
                depth += 1
            elif code[j] == ")":
                depth -= 1
                if depth == 0:
                    break
            j += 1
        if j >= len(code):
            return
        yield i, i + n, j
        pos = j + 1


def texture_arrayness(code):
    """Map texture variable name -> whether it is an array texture.

    WGSL places the array index before the level/depth argument, so the
    insertion point of an explicit level depends on the texture's type.
    """
    out = {}
    for m in TEXTURE_VAR.finditer(code):
        out[m.group(1)] = "_array" in m.group(2)
    return out


def fix_sampling(code):
    """Rewrite implicit-derivative samples to explicit level 0 (idempotent)."""
    arr = texture_arrayness(code)
    count = 0
    for name, (level_name, _) in SAMPLE_LEVEL.items():
        out, pos = [], 0
        for start, op, close in find_call(code, name):
            args = split_args(code[op + 1:close])
            if len(args) < 3:
                continue
            tex = args[0].strip()
            is_array = arr.get(tex)
            if is_array is None:
                # Unknown texture type: leave the call alone and let the next
                # sweep report it, rather than emit a wrong argument order.
                continue
            base = 3 + (1 if is_array else 0)   # after coords + array index
            if name == "textureSampleCompare":
                # textureSampleCompareLevel has no level argument: it samples
                # level 0 by definition, so the call is a pure rename.
                new = f"{level_name}(" + ",".join(args) + ")"
                out.append(code[pos:start])
                out.append(new)
                pos = close + 1
                count += 1
                continue
            if name == "textureSampleBias":
                if len(args) <= base:
                    continue
                args = args[:base] + ["0f"] + args[base + 1:]
                new = f"{level_name}(" + ",".join(args) + ")"
                out.append(code[pos:start])
                out.append(new)
                pos = close + 1
                count += 1
                continue
            else:
                insert_at = base
                if len(args) < insert_at:
                    continue
            args = args[:insert_at] + ["0f"] + args[insert_at:]
            new = f"{level_name}(" + ",".join(args) + ")"
            out.append(code[pos:start])
            out.append(new)
            pos = close + 1
            count += 1
        if out:
            out.append(code[pos:])
            code = "".join(out)
    return code, count


def fix_text(code, stage=None):
    notes = []
    code, n = fix_sampling(code)
    if n:
        notes.append(f"sample-level={n}")
    for bad, good in CONST_FIXES:
        if bad in code:
            code = code.replace(bad, good)
            notes.append(f"const:{bad}->{good}")
    # WebGPU forbids read_write storage in the vertex stage; these shaders
    # only read the buffer, so a read-only declaration is faithful.
    if stage == "vs" and "var<storage, read_write>" in code:
        code = code.replace("var<storage, read_write>", "var<storage, read>")
        notes.append("vs-storage-read")
    return code, notes


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cache", default="build/shader-cache")
    ap.add_argument("--report", required=True, help="JSON: key -> [Tint errors]")
    ap.add_argument("--keys", nargs="*")
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()
    cache = Path(args.cache)
    manifest_path = cache / "manifest.json"
    manifest = json.loads(manifest_path.read_text())
    report = json.loads(Path(args.report).read_text())
    keys = args.keys or list(report)
    fixed = 0
    for key in keys:
        errs = report.get(key) or []
        if not errs:
            continue
        entry = manifest["shaders"].get(key)
        if not entry:
            print(f"{key[:16]}: no manifest entry")
            continue
        path = cache / entry["wgsl"]
        code = path.read_text()
        out, notes = fix_text(code, entry.get('stage'))
        if out == code:
            print(f"{key[:16]}: no fixable pattern ({'; '.join(errs)[:100]})")
            continue
        if not args.dry_run:
            path.write_text(out)
        entry["tint_fixes"] = notes
        fixed += 1
        print(f"{key[:16]}: {', '.join(notes)}")
    if not args.dry_run and fixed:
        manifest_path.write_text(json.dumps(manifest, indent=1))
    print(f"fixed {fixed}/{len(keys)}")


if __name__ == "__main__":
    raise SystemExit(main())
