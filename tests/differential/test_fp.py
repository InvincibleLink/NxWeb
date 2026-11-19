#!/usr/bin/env python3
"""Scalar FP differential test."""
from __future__ import annotations

import math
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from harness import Harness, ROOT  # noqa: E402


def f32(x: float) -> int:
    return struct.unpack("<I", struct.pack("<f", x))[0]


def f64(x: float) -> int:
    return struct.unpack("<Q", struct.pack("<d", x))[0]


def main() -> int:
    h = Harness(ROOT / "tests/guest/fp.c", "fp")
    cases: list[tuple[bool, str]] = []

    def check(fn, args, *, want_x0=None, want_s=None, want_d=None):
        r = h.call(fn, args)
        ok = True
        detail = []
        if want_x0 is not None:
            ok &= (r.x0 & 0xFFFFFFFFFFFFFFFF) == (want_x0 & 0xFFFFFFFFFFFFFFFF)
            detail.append(f"x0={r.x0:#x}")
        if want_s is not None:
            ok &= r.v0s == want_s & 0xFFFFFFFF
            detail.append(f"s0={r.v0s:#x}")
        if want_d is not None:
            ok &= r.v0d == want_d & 0xFFFFFFFFFFFFFFFF
            detail.append(f"d0={r.v0d:#x}")
        cases.append((ok, f"{fn}{tuple(args)} -> {', '.join(detail)}"))

    check("fadd_s", ["s1.5", "s2.25"], want_s=f32(3.75))
    check("fadd_d", [1.5, 2.25], want_d=f64(3.75))
    check("fmul_s", ["s1.5", "s2.5"], want_s=f32(3.75))
    check("fsub_s", ["s5.5", "s2.0"], want_s=f32(3.5))
    check("ddiv", [7.5, 2.5], want_d=f64(3.0))
    check("f2i", ["s-3.9"], want_x0=0xFFFFFFFD)
    check("f2u", ["s3.9"], want_x0=3)
    check("i2f", [-2], want_s=f32(-2.0))
    check("l2d", [123456789], want_d=f64(123456789.0))
    check("flt", ["s1.0", "s2.0"], want_x0=1)
    check("flt", ["s2.0", "s1.0"], want_x0=0)
    check("feq", [3.0, 3.0], want_x0=1)
    check("fsq", ["s9.0"], want_s=f32(3.0))
    check("fabs_d", [-4.5], want_d=f64(4.5))
    check("fneg_s", ["s2.5"], want_s=f32(-2.5))
    check("fmin_s", ["s1.5", "s2.5"], want_s=f32(1.5))
    check("fmax_d", [1.5, 2.5], want_d=f64(2.5))
    check("fsel", ["s3.5", "s4.5", 1], want_s=f32(3.5))
    check("fsel", ["s3.5", "s4.5", 0], want_s=f32(4.5))
    check("f32_round", ["s2.75"], want_s=f32(2.0))

    return h.report(cases)


if __name__ == "__main__":
    raise SystemExit(main())
