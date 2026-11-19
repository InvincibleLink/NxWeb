# Iteration log

Each round: **Completed / Not completed / Next goal / Evidence**. Evidence means commands,
test output, screenshots (gitignored if game-derived) and the commit/tag.

---

## R0 — Bootstrap & go/no-go

**Date:** 2026-11-19
**Goal:** repository scaffold; install emsdk/CMake/Ninja/Python deps/naga/Playwright;
prove (1) 3.5 GB wasm memory + pthreads + SIMD, (2) WebGPU rendering, (3) Playwright
self-test under COOP/COEP; commit `r0-bootstrap`.

**Completed:**
- [ ] git init + scaffold
- [ ] toolchain install (pinned)
- [ ] COOP/COEP + Range dev server
- [ ] spike A: memory/threads/SIMD
- [ ] spike B: WebGPU from wasm
- [ ] spike C: Playwright e2e
- [ ] VS Code tasks
- [ ] docs + upstream pins

**Not completed:** —

**Next goal:** R1 — import/verify BOTW artifacts, parse modules, RomFS bridge.

**Evidence:** —

---

## Template for later rounds

```
## RN — <name>
**Date:**
**Goal:**
**Completed:**
- [ ] ...
**Not completed / blockers:**
**Next goal:**
**Evidence:** <commands, logs, screenshots, commit/tag>
```
