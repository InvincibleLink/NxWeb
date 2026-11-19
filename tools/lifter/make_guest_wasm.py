#!/usr/bin/env python3
"""Generate the C wrapper that runs lifted fixture functions in wasm."""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--manifest", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    args = ap.parse_args()
    man = json.loads(args.manifest.read_text())
    by_name = {f["name"]: f["addr"] for f in man["functions"] if f["lifted"]}

    lines = ['#include "cpu.h"', '#include "nx_ops.h"', '#include <emscripten.h>', "#include <stdio.h>", "#include <string.h>", ""]
    for a in sorted(by_name.values()):
        lines.append(f"void fn_t_{a:x}(Ctx *c);")
    lines.append("")
    lines.append("static Ctx g;")
    lines.append("static char g_json[8192];")
    lines.append("")
    lines.append("static void run_one(uint64_t addr, uint64_t a0, uint64_t a1, uint64_t a2) {")
    lines.append("  memset(&g, 0, sizeof g);")
    lines.append("  g.x[0] = a0; g.x[1] = a1; g.x[2] = a2;")
    lines.append("  switch (addr) {")
    for name, a in sorted(by_name.items()):
        lines.append(f'    case {a:#x}ull: fn_t_{a:x}(&g); break; /* {name} */')
    lines.append("    default: break;")
    lines.append("  }")
    lines.append("}")
    lines.append("")
    # selftest: a compact set of arithmetic/memory cases.
    checks = []
    if "add3" in by_name:
        checks.append(('add3', by_name['add3'], "(1, 2, 3)", 6))
        checks.append(('add3b', by_name['add3'], "(-1, 2, 5)", 6))
    if "loop_sum" in by_name:
        checks.append(('loop_sum', by_name['loop_sum'], "(100)", 4950))
    if "cond" in by_name:
        checks.append(('cond', by_name['cond'], "(3, 7)", 4))
    if "shift_mix" in by_name:
        checks.append(('shift_mix', by_name['shift_mix'], "(0x12345678)", 0x913311EB))
    if "ubfx_test" in by_name:
        checks.append(('ubfx', by_name['ubfx_test'], "(0xABCD12345678)", 0x3456))
    if "sel" in by_name:
        checks.append(('sel_gt', by_name['sel'], "(5, 2)", 15))
        checks.append(('sel_le', by_name['sel'], "(2, 5)", 12))

    lines.append("EMSCRIPTEN_KEEPALIVE")
    lines.append("int nx_selftest(void) {")
    lines.append("  int failures = 0;")
    lines.append('  snprintf(g_json, sizeof g_json, "{\\"cases\\":[");')
    for label, addr, args_s, want in checks:
        vals = [int(x, 0) for x in args_s.strip("()").split(",")] if args_s != "()" else []
        vals += [0] * (3 - len(vals))
        lines.append(f"  run_one({addr:#x}ull, {vals[0]:#x}ull, {vals[1]:#x}ull, {vals[2]:#x}ull);")
        lines.append(f"  {{ int ok = ((uint64_t)g.x[0] == {want & 0xFFFFFFFFFFFFFFFF:#x}ull);")
        lines.append(f"     failures += !ok;")
        lines.append(f'     snprintf(g_json + strlen(g_json), sizeof g_json - strlen(g_json), "%s{{\\"name\\":\\"{label}\\",\\"ok\\":%d,\\"x0\\":\\"%#llx\\"}}", strlen(g_json) > 11 ? "," : "", ok, (unsigned long long)g.x[0]); }}')
    # memory case
    if "memtest" in by_name:
        lines.append(f"  nx_mem_init(1 << 20);")
        lines.append(f"  run_one({by_name['memtest']:#x}ull, 0x1000, 42, 0);")
        lines.append("  { int ok = (g.x[0] == 85 && nx_mem[0x1000] == 42 && nx_mem[0x1008] == 43);")
        lines.append("    failures += !ok;")
        lines.append('    snprintf(g_json + strlen(g_json), sizeof g_json - strlen(g_json), "%s{\\"name\\":\\"memtest\\",\\"ok\\":%d,\\"x0\\":\\"%#llx\\"}]}", strlen(g_json) > 11 ? "," : "", ok, (unsigned long long)g.x[0]); }')
    else:
        lines.append('  snprintf(g_json + strlen(g_json), sizeof g_json - strlen(g_json), "]}");')
    lines.append("  return failures;")
    lines.append("}")
    lines.append("")
    lines.append("EMSCRIPTEN_KEEPALIVE const char *nx_selftest_json(void) { return g_json; }")
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text("\n".join(lines) + "\n")
    print(f"wrote {args.out} ({len(checks)} checks)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
