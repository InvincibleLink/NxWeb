# Iteration log

Each round: **Completed / Not completed / Next goal / Evidence**. Evidence means commands,
test output, screenshots (gitignored if game-derived) and the commit/tag.

---

---

## C3 — Window progress, draw capture and normalized color targets

**Date** 2026-12-18

**Completed** Pipeline compilation overlaps within the eight-layout budget. Packets sharing a pending layout reuse its request. Capture accounts for possible retries and releases the NVN lock before waiting. RGBA16_UNORM attachments keep native writes and use an RGBA32F copy for filtered reads. Native test stubs yield to production diagnostic symbols.

**Evidence** Reused 136 O1 objects from b01614accdb211f1 and relinked. All 63 browser gates, 13 runtime tests and 3,685 differential cases passed. A synthetic burst submitted 106,060 packets in order across 200 retries. A two-thread Wasm probe verified lock release, wakeup and recovery after a one-second timeout. See /tmp/nxweb-flow-{build,gates,runtime2,burst,atomics}.log and /tmp/nxweb-flow-test_*.log.

**Live check** The default 300 s window and continuity checks passed with 548,044 draws, 112/112 tracked compositor draws, 206 normalized copies and no GPU errors, ring overwrites or queue evictions. This run recorded no producer waits. The previous concurrent-only run evicted 18,256 packets. The difference alone does not establish the effect of throttling.

**Not completed** The last window sample had 6.2% nonzero pixels and a maximum RGB sum of 24/765. The screenshot remains very dark. R6/G3 is open. Next trace the HDR inputs to the compositor, resolve missing shader variants and handle the 63 BC4 volume target failures. See /tmp/nxweb-flow-scene-default.{log,json,png}.

## Lifter - NEON table lookups and variable shifts in Havok bounds

**Date** 2026-12-18

**Observed** Both local fault captures (Dec 17 havok and Dec 18 hkw) show w22=0x1feb9 at 0x3041c08. The loop at 0x3041d10 loads a halfword and continues while it is below w22. No halfword can terminate that scan. The tagged pointer was read after the scan ran past its bounds. The pool field alone cannot establish an initialization fault.

**Completed** The coordinate producer at 0x30a17cc uses two-register TBL with an overlapping destination, followed by USHL. Use the final operand for indices, retain the whole table until writeback and interpret shift counts as signed low bytes. Shared host probe stubs let all five native test runners link. The two new failing cases now pass, with an additional 8B alias and invalid-index case.

**Evidence** All 3,678 native cases passed. A local comparison of the six instructions through 0x30a17e0 matched Unicorn for 1,024 synthetic inputs using the actual index vectors. Another 5,632 comparisons covered 22 instruction forms with all 256 counts or indices. See /tmp/nxweb-shift-{oracle,wide}.py and /tmp/nxweb-shift-test_*.log.

## C3 - Collision bounds, byte vertex inputs and BC volumes

**Date** 2026-12-18

**Completed** The first two scene runs still failed in collision processing at 167 s and 181 s. Fixed overlapping USHLL at 0x3041c3c and 0x3041c44, including signed and high-half variants. Revision cbdc3115b01cc79f built 136/136 parts at O1. All 3,680 native cases passed. WebGPU then rejected packed byte indices at location 6. Linking the integer inputs with bit-preserving casts eliminated the nine pipeline failures. The following run exposed a missing BC sliced 3D feature request. All 58 browser gates passed using the game device for BC volume readback.

**Live check** The 300 s default run passed its configured checks with 321,448 draws, 4,060 replay frames and zero GPU or pipeline errors. The window remained black. Guest presents stopped at 14,565 by 195 s, while CPU steps kept increasing. The optional stall key now excludes CPU steps. Offline replay of the recorded progress with a 60 s limit detected the stall at 270.059 s. Next, measure collision job progress on tid 30 and sample window inputs through the stage 12 to 0 transition. See /tmp/nxweb-bc3d-scene-default.{log,json,png,progress.jsonl}.

## C3 — Copy rendered depth attachments for float texture reads

**Date** 2026-12-17

**Observed** The 1×1 RGBA32F producer `95a4d920` samples a 1280×720 depth allocation (format 0x34, D32F) through a `texture_2d<f32>` vertex binding. The replay only routed `texture_depth_*` bindings through the rendered depth attachment; float bindings fell back to the CPU-decoded r16float store entry, which is all zeros because depth is written on the GPU. The zero propagated through RG11B10, the RGB10A2 composite and the window blit.

**Completed** Added `prepareDepthFloatReads`/`copyDepthToFloat` in `nvn-replay.js`: before each consumer pass, a full-screen fragment `textureLoad` copies the depth attachment into an r16float color texture per mip/layer; `bindGroup` selects that cached copy for non-depth float bindings whose descriptor is a depth format (the R16_UNORM conversion path is unchanged). A D32F sampler regression reads back [64,0,0,255] from a 0.25 depth value, and all 57 non-diagnostic browser gates pass in 12.9 s.

**Live check** A strict default run recorded 563 depth-float copies with zero GPU errors. The copied 1280×720 texture reads 921,600 nonzero pixels (max 0x3b97), and `95a4d920` binds the copy (`snap=false copy=true`). Its 1×1 RGBA32F outputs `a5b91480/a5b91500` still read zero, as do `0x967eb200` and the window; the vertex shader's sampled-value condition remains to be traced. See `/tmp/nxweb-20261217-c3-default-depthfloat.{log,json}`, `/tmp/nxweb-20261217-depthfloat-gates2.log`.

## Lifter — Preserve NEON lane indices in moves and single-lane structure access

**Date** 2026-12-15

**Observed** The window/view matrices the guest builds with channel moves came out wrong. The emitter wrote `mov vD.s[3], vN.s[1]` as a write to lane 0, so every matrix built with lane inserts was silently corrupted. A new 210 s run then aborted at an unsupported `ld4 {v16.4s, ...}` (the register list was split on commas inside the braces, so the instruction was never lifted) and later at `cmeq d4, d3, d2` (capstone prints scalar registers as `d3`, which the compare path could not parse). Single-lane `ld1/st1` forms were also emitted as 128-bit whole-register moves without their post-index update.

**Completed** Indexed destination lanes now write exactly that lane at the source element width, and `dup` converts from the source element width. Structure load/store parses the brace-delimited register list, honours explicit and implicit 64-bit element counts, moves only the addressed lane for single-lane forms, and applies the post-index immediate read from the disassembly text when capstone omits it. Scalar compares accept `dN/sN` and indexed `vN.elem[i]` operands. New differential fixtures `tests/guest/simd_lane.c` and `tests/differential/test_simd_lane.py` cover lane moves, single-lane load/store with post-index, and `ld4 {v.2s,...}` de-interleaving; all 3 cases pass.

**Verification** A full relift (revision `f05806b786bd486e`) compiled 136/136 parts at O1 and linked with exit 0. The 56 non-diagnostic browser gates passed in 13.1 s, and the instruction coverage scan reports 8,693,304 of 8,693,481 main-module instructions liftable (100.00%; the remaining 177 are disassembly boundaries). A strict default 210 s run reached stage 12/task 6 in 211.713 s with 217,843 draws, 3,889 frames, zero GPU errors, 222,535 c1 bindings, 668 depth clears and eight present identity checks. The 1920×1080 window still read back black (0.0% non-black, maximum 0); the captured window uniform block has no 4×4 transform in bytes 16..79, and the intermediate composite program changed to an unmapped `a538a278`. See `/tmp/nxweb-20261215-lifter-fix4-build.log`, `/tmp/nxweb-20261215-lifter4-gates.log`, `/tmp/nxweb-20261215-c3-default-lane4.{log,json,png}`.

---

## C3 — Bind static shader c1 constants and preserve frame order across budget deferrals

**Date** 2026-12-15

**Observed** 5,658 cached shaders reference Maxwell constant bank 1 (c1). The local reference runtime treats c1 as the shader package's own static constant segment (256 bytes for 5,612 of them) and binds it at offset zero of a zero-padded buffer. The WebGPU replay classified cbuf_slot 1 as reserved and bound 64 KiB of zeros, so shaders read zero for luminance, fade and tint constants. Separately, a read-only pass trace of target 0x967eb200 showed 14,962 nonzero pixels, then a budget-deferred packet (seq 30196 executed after seq 30197) re-entered a fresh render call with an empty touched map and used loadOp clear, wiping the target to zero.

**Completed** The offline manifest carries an optional c1 hex segment, backfilled from the local inventory with `translate_wgsl.py --refresh-c1` for 5,621 of 10,047 entries. The replayer decodes it into a per-device, per-shader 64 KiB uniform buffer; entries without c1 keep the previous reserved counter and zero buffer. Pipeline-budget exhaustion now defers the entire remaining tail in original order instead of rendering later packets first, and per-frame first-use attachment state survives across render calls for a split frame. Synthetic tests cover c1 pixel readback [255,128,191,255] and deferral load order clear→load.

**Verification** All 56 non-diagnostic browser gates passed in 13.7 s and the shader reflection unit tests passed. A strict default 210 s run completed in 212.155 s at stage 12/task 6 with 269,693 draws, 4,641 frames, zero GPU errors, 91,163 c1 bindings, zero reserved or unbound uniforms, 2,449 depth clears and eight present identity checks. The pipelineBudget skip counter fell from 3,439 to 16 and the window still read back black at 0.0% non-black, maximum 0. A separate run in the same build hit the pre-existing intermittent guest fault `unlifted target addr=0x1000000000e pc=0x2ffbfdc` at 158 s in stage 11/task 3. See `/tmp/nxweb-20261215-c3-default-ordered.{log,json,png,progress.jsonl}`, `/tmp/nxweb-20261215-{c1,deferral}-gates.log`, `/tmp/nxweb-20261215-scene-pass-summary.json`.

---

## C3 — Record guest depth state and ordered depth clears

**Date** 2026-12-12

**Observed** NVN setters wrote the depth descriptor, but binding it had no effect. Every depth pipeline used less with writes enabled. The initial GPU test painted red in the columns that should have failed never and greater.

**Completed** Append eight bytes after the complete uniform table (3192 total). Snapshot the low six descriptor bits at bind time. Place depth clears in their own ordered slots, preserving zero, fractional values and clears without a following draw. Release prior inline references on slot reuse. Match pipeline identity to the effective compare and write modes, preserving legacy defaults for absent bindings. A disabled depth test never writes. Seven GPU columns cover the old default, never, greater, disabled testing, write masking and mid-frame clears to zero and one. Native fixtures now share the missing browser watch cells and link production callbacks.

**Verification** O1 build succeeded with the previous generated dispatch and runtime warnings. All 54 non-diagnostic browser tests passed in 12.4 s. All eight NVN sanitizer fixtures passed in 42.782 s after correcting the standalone linkage. See `/tmp/nxweb-20261212-depth-state-{red,build,gates,native-suite,link-red,native-green}.log`.

**Live verification** A strict default 210 s run completed in 214.278 s and reached stage 12/task 6 with exp=0, 42,560 draws and 3,010 frames. GPU errors, unbound or unreflected uniforms, upload failures and inline failures were all zero. The replay recorded 595 depth clears and depth-mode counts of 6,098 (9), 3,789 (11), 1,297 (13), 422 (16), 1,652 (17), 3,422 (19), 80 (25) and 239 (35). All eight window identity checks passed; the 1920×1080 window still read back black with maximum RGB 0. Remaining skips were 3,439 pipeline-budget deferrals, 230 render-target reasons and 36 missing programs, with 186 texture defaults. The draw count was lower than the prior 241.945 s run; the guest still reached stage 12 naturally. See `/tmp/nxweb-20261215-c3-default-depth-state.{log,json,png,progress.jsonl}`, `/tmp/nxweb-20261215-depth-state-{build,run}.log`.

---

## C3 — Retain color when the descriptor changes on the same subresource

**Date** 2026-12-12

**Observed** A bounded post-submit trace links the window to RGB10A2 storage `0x9d36ae00` and its main input RG11B10 storage `0x967eb200`. Three complete samples found all three images black. A separate trace inserted copies directly after individual passes in the same encoder. On each of guest frames 16165, 16167, 16169 and 16171, serial 1064 left 70,428 nonzero RGB pixels. Serial 1246 then used a clear load operation on the same allocation and left zero. Subsequent passes reloaded the black image. This narrows the loss to the transition between passes. Neither trace changes guest progression.

**Completed** Track first use by the cached attachment view for each allocation, mip and layer or volume slice. Record initialization only after a pass ends. Preserve multisample contents for later loads. An isolated WebGPU regression initially lost a red pixel when the same layer returned through another serial. It now retains red while the other layer and mip each clear blue. The 52-test non-diagnostic suite passes in 12.1 s.

**Live verification** Default strict run (211.998 s) reached stage 12/task 6 with 302,162 draws, 4,064 blits, zero GPU errors, unbound uniforms or queue drops. The aliases now load. The 1920×1080 window still reads black. A separate 185 s instrumented run recorded 213,981 draws with zero GPU errors. All 24 immediate pass samples on frames 15826, 15828, 15830 and 15832 were zero, including the draw by 0xa538aef0. These are different frames and the change also preserves depth. The original nonzero result cannot be assumed to persist.

**Open** The replay still infers first use and lacks full explicit clear handling. Next, test the fixed less/write depth policy against recorded NVN bindings. No title acceptance yet.

**Evidence** `/tmp/nxweb-20261212-c3-default-attachment.log` lines 124144, 124716–124719 and 157402–157464, `/tmp/nxweb-20261212-attachment-passes.log` lines 130830–131077. `/tmp/nxweb-20261212-window-chain.log` lines 134998–135005, 148170–148174 and 159598–159602. See `/tmp/nxweb-20261212-scene-passes.log` lines 131179–131379 and `/tmp/nxweb-20261212-attachment-{red,green,gates}.log`.

---

## C3 — Complete draw packets and preserve depth-array data

**Date** 2026-12-12

**Completed** The worker retains every nonzero stage/slot pair from all 96 texture entries. It checks the next frame boundary before cutting the queue, keeping the open tail and counting evictions separately. A 700-packet frame followed by a single new packet previously replayed zero draws for three ticks. The corrected queue drains it once. A WebGPU regression reads green from the explicit window after draw 513 uses the ninth binding, with zero fallback textures.

**Live failures and fixes** The initial strict run stopped at 137.701 s after encountering 4,023 packets with more than eight bindings and five oversized batches, including 1,615 packets in one frame. Newly visible bindings exposed an R16Float/Depth type mismatch. The first correction recovered the 720×720×3 D16 attachment. The next run isolated a different 360×360×3 R16_UNORM source at 137.553 s. Comparison consumers now receive a D16 copy of each R16 color plane encoded before the pass. Its precision is limited by the existing R16Float color representation. Both three-layer fixtures read [128,64,191,255].

**Uniform ABI** Reflected user indices 4–13 were outside both the C and JS limits. A 960-byte extension carries ten additional ranges per stage after the original 2,224-byte prefix. Shorter packets retain their legacy offsets. The native red test failed at stage 1 slot 4. ASan/UBSan now passes with single and multi-bind calls, slot 13, rejected slot 14, inline versions and ring wrap, including in an isolated index export. O1 relink and 51 browser gates passed.

**Evidence** `/tmp/nxweb-20261212-{packet-red,queue-red,replay-pixel-gates,depth-array-red,r16-red,r16-green,ub-check,ub-index,ub-build,depth-ub-gates}.log`. See `/tmp/nxweb-20261212-c3-default-replay-packets.log` lines 97221–97222 and 126258, and `/tmp/nxweb-20261212-c3-default-depth-sampling.log` lines 127182–127215.

**Combined acceptance** The 241.945 s strict exp=0 run reached stage 12/task 6. It replayed 416,504 draws with zero GPU errors, unbound user uniforms, uniform upload failures or JS queue evictions. It recorded 420,473 extended uniform packets, 369,087 packets with over eight textures, 546 oversized batches, 1,632 depth attachment reads and 1,633 R16 conversions. The JS queue ended with one packet. This does not count native ring overwrites. See `/tmp/nxweb-20261212-c3-default-depth-ub.{log,json,png,progress.jsonl}`, lines 89580, 96047–96048, 124174 and 124196.

**Open** 3,808 texture defaults, 1,255 noProgram events, 2,868 pipeline budget deferrals and 1,595 fmt2a render target failures remain. The window participated in a one-draw pass but read back black at frame 5044 (lines 174886 and 174911). Trace the input images of that final pass. Title and playable acceptance remain open.

---

## Runtime — Preserve guest virtual core affinity

**Date** 2026-12-12

**Evidence before the change** The optional physical write history now captures a bounded stack word at the time of each store. At record `0x9fae3088`, tid 7 published a pointer and tid 6 overwrote its low byte. These two publishers and tid 1 used separate stacks but saved workspace index zero at SP+0x3c. The run faulted after 152.275 s. See `/tmp/nxweb-20261212-c3-default-workspace-index.log` lines 123249–123266.

**Completed** CreateThread retains w5. GetThreadCoreMask, SetThreadCoreMask and GetCurrentProcessorNumber use per-thread virtual affinity with a shared process mask of 7. The optional stack sample is disabled by default. Isolated staged sanitizer tests pass, as do the O1 runtime relink and all 44 browser gates. See `/tmp/nxweb-20261212-core-{index,native,build,gates}.log`.

**Live verification** Both exp=0 runs naturally reached stage 12/task 6 with no bad slot, unlifted target, GPU error or uniform upload failure. With write history enabled, 303.016 s yielded 371,003 replay draws. With it disabled, 302.935 s yielded 384,018 draws. The two workers select cores 1 and 2 in both runs. No fault dump was generated to directly compare post-fix workspace indices. See `/tmp/nxweb-20261212-c3-default-core-{affinity,recheck}.{json,log,png}`, recheck lines 2526, 2543 and 216505. The abandoned core-default launch had no samples and is excluded.

**Open** Host threads sharing one virtual core are not serialized. Window readbacks and screenshots remain black. Investigate packet completeness and window producers before title acceptance.

---

## Runtime — Physical-cell provenance identifies the corrupting byte store

**Date:** 2026-12-12
**Completed:** Optional `traceWrites=1` keeps four events per physical eight-byte cell across a bounded 64 KiB range; aliases share history and unrelated publishing cannot evict the corrupt slot. Ordinary store intents and completed exclusive/host/FS/NVN/MapMemory spans are distinguished. Default runs keep tracing disabled. Native ASan/UBSan tests cover 10,000 unrelated publications, byte mutation, aliases, cross-page SIMD, CAS success/failure, and host spans; the independently staged source passes too. O1 136/136 build passes; all 44 browser gates pass after the separate R1 readiness fix.
**New evidence:** The traced default run naturally reaches stage 12 and faults after 146.126 s. At record `0x9fae3080`, seq 72826 records tid 7 publishing `0xca6741b8` at PC `0x24e8da4`; seq 72919 records tid 1 writing one byte at the same address from PC `0x24e8d94`, yielding `0xca674101`. Tid 6 also writes that cell. Static code identifies the latter as `strb w8,[x9,#0x10]`: one record's +16 field overlaps another record's object pointer. This withdraws the earlier claim that no explicit write produced the corrupt pointer. Metadata order alone is not architectural completion order, but the observed intents and actual fault-time value establish the overlapping byte-store path.
**Not completed:** Why the threads reuse overlapping record storage. The final complete 140 s sample has 26,795 replay draws and zero GPU errors; title/playable acceptance remains open.
**Next goal:** Capture the writer's saved workspace index at `[sp+0x3c]` and compare per-index cursor ownership. SVC 0x10 returning constant core zero is a candidate semantic gap, not yet an established cause.
**Evidence:** `/tmp/nxweb-20261212-provenance-{native,index,build,ready-gates}.log`, `/tmp/nxweb-20261212-c3-default-write-history.{json,log,png,progress.jsonl}`, log lines 124367–124385.

---

## R1 — Await nested Range worker readiness before blocking

**Date:** 2026-12-12
**Completed:** Two consecutive R1 runs timed out in the parent's first blocking read while the other 43 browser gates passed. The Range child now sends ready after installing its handler; the parent awaits that handshake before `Atomics.wait`, with explicit startup failure/timeout handling. The regression delays child-script startup by 250 ms and passes twice (2.3 s), retaining the three real file size/hash checks. The complete 44-test non-diagnostic suite then passes (13.1 s). No read timeout was increased; the game worker's production XHR path is unchanged.
**Not completed:** The A17 bad-record fault remains under investigation. An independently opt-in physical-cell history recorder has built and passed native sanitizer tests; its full diagnostic run is in progress.
**Evidence:** `/tmp/nxweb-20261212-provenance-gates.log`, `/tmp/nxweb-20261212-provenance-r1-retry.log`, `/tmp/nxweb-20261212-r1-ready.log`, `/tmp/nxweb-20261212-provenance-ready-gates.log`.

---

## Runtime — Reset host SDK TLS on guest-page reuse

**Date:** 2026-12-12
**Completed:** Guest thread startup now clears both the guest TLS page and the host SDK slot table keyed by that page, before dispatch. The stack guard and startup share `guest_layout.h`. The old implementation reproduces inherited slot value `0x1111` after guest-page reset; the fix clears all 256 SDK slots while preserving other live bases. ASan/UBSan tests cover 2,000 reuses and four concurrent owners. The independently staged source passes the same test, without unrelated working-tree changes. O1 build passes (lifter `e42f1642be7f9b35`, compiler `3dfe6c3cc1935d9c`), as do all 44 non-diagnostic browser tests (13.4 s).
**Live evidence:** Sixteen bounded `[tls] reset` lines show real reused pages carrying 2–4 old slots. The planned 300 s default run aborts at 228.210 s during stage 11 cleanup: record `0x9fae35e0`, count 1/index 0, value `0xca674101`, unlifted target `0xb5a0bce8` at PC `0x24eef84`. The last complete 220 s sample reports 27,491 replay draws and zero GPU errors; eight `[fbpass]` lines show pre-pass feedback snapshots. The screenshot remains black. This fixes a verified TLS lifetime defect, not the bad-slot fault or title acceptance.
**Diagnostic correction:** The old `[lwrite]` address filter excluded the actual `0x9fae...` tables. Correcting it catches real publisher writes, but the 240-line quota still expires before the fault. The diagnostic remains in the existing uncommitted work, separate from this TLS milestone. Static code obtains table bases from a per-index workspace cursor at `[[0x3cc2928]+s32(w4)*0x58+0x40]`; the earlier stack-table classification is unproven. Previous write-side exclusion claims are withdrawn.
**Next goal:** Retain the last writer per record, or reserve the logging quota for anomalous writes; trace workspace index/cursor reuse and host bulk-write coverage. Do not mask tags or skip records.
**Evidence:** `/tmp/nxweb-20261212-tls-{red,green,index,build}.log`, `/tmp/nxweb-20261212-all-gates.log`, `/tmp/nxweb-20261212-watch-{red,green}.log`, `/tmp/nxweb-20261212-c3-default-tls-reset.{json,log,png,progress.jsonl}`.

---

## Runtime — A17 bad-slot write-side boundary

**Date:** 2026-12-07
**Completed:** Exact bad-slot probes repeatedly capture `record_va` in the guest stack table with valid `count/iter`, but value `0xca674101` is consumed through the unmasked `ldr [x25]` path at `0x24eef68` and faults at `0x24eef84`. Publisher reads at `0x24e8da0` only saw the valid `0xca6741b8`; no `pub*` hit occurred. Ordinary 4/8-byte stores, `nx_st128` halves, alias-aware physical stores, successful exclusive CAS, override/MapMemory/NVN/fs copy scans, and exact stack badwrite/lwrite watches saw no write of `0xca674101`. Per-descriptor count tracking saw use equal published count.
**Correction:** The earlier “publisher creates the bad table” and “consumer overruns count” explanations are unsupported. Publisher-derived `[par]` did not register the table containing the bad record; the strongest remaining hypothesis is a pre-existing/reused stack table or initialization snapshot referenced during the st=11 to st=12 handoff. This is a hypothesis, not a fix.
**Not completed:** The stack-table producer/reuse path and its clearing/lifetime protocol remain unidentified. The strict 300 s run still aborts after stage 12; a 170 s run passed with `gpuErrors=0`, `bound uniforms=33424`, `uploadFailed=0`.
**Next goal:** Trace the exact stack-table pointer at `0x24eeeb4` through its caller frame and stack-page reuse/initialization. Do not mask bit0 or skip the bad record.
**Evidence:** `/tmp/nxweb-20261207-c3-default-badlist.log`, `/tmp/nxweb-20261207-c3-default-dlist-correct.log`, `/tmp/nxweb-20261207-c3-default-dring2.log`, `/tmp/nxweb-20261207-c3-default-pubwatch2.log`, `/tmp/nxweb-20261207-c3-default-xbad.log`, `/tmp/nxweb-20261207-c3-default-fsread.log`.

---

## GPU — Strict MRT validation and WebGPU validation gaps

**Date:** 2026-12-06
**Completed:** The four-slot MRT work was validated on the O1 wasm end to end. All 44 non-diagnostic browser gates pass (18.4 s; `r1` had one transient `RomFS read timed out` and passes alone in 1.1 s). The strict 300 s `-mrt-formats` scene reaches the natural `stage 12 / task 6` transition, with `mixedTargetPipelines=33`, `depthOnlyPasses=26`, `texWritesApplied=80`, `inlineFailures=0`.
**Gaps found and fixed (each reproduced by the strict run first):**

- Pipeline creation rejected blending on RGBA32Float HDR targets: the device now requests `float32-blendable` when the adapter exposes it.
- A draw used nine vertex streams (1 vertex + 8 instance streams, stride 16), above WebGPU's eight-buffer layout limit; same-stride instance streams are now interleaved pairwise (`mergedVertexStreams`), with the merged buffer filled per instance at draw time.
- Two color slots may alias one NVN storage; WebGPU rejects the same texture twice in a pass. `targetSlots()` dedupes by the same storage key `targetTexture` uses and both the pipeline targets and the render pass now share that shape (null alias slots discard writes; `aliasedColorSlots` counts them).
- Compressed textures whose width/height are not multiples of the 4x4 block (350x256 BC1) are now allocated rounded up (352x256); sampling coordinates are normalized so the view is unchanged.
- Indexed strip draws need `stripIndexFormat` matching the index width; it is now part of the pipeline state and cache signature.
- NVN attributes may sit at offsets that are not 4-aligned (e.g. offset 18); such attributes are byte-copied into the appended per-vertex area by the existing repack path (`copy` conversion).
**Not completed:** The next strict-run blocker is a feedback usage conflict: a 1280x720 RGBA8Unorm texture is sampled while it is also a color attachment in the same pass, which WebGPU forbids (NVN aliases the storage). A non-strict baseline could not measure the full error mix because the guest aborted. Separately, an intermittent guest wild call recurs in roughly half the runs: `[nx] guest memory fault: unlifted target addr=0xb5a0bce8 pc=0x24eef84` in `fn_main_14eec60` (call through `[[x25]]+0x38`). The element table holds `x25=0xca674101` (unaligned) next to valid elements such as `0xca6741b8` (vtable `0x3bb7170`). `nx_fault` now dumps `x25..x28` and the element window; a filtered `[ic2]` probe logs misaligned or implausible load-site elements.
**Next goal:** Capture the load-site value of the suspicious element, then decide whether the guest list is corrupt (host HLE data/write) or the element is tagged; after that resolve the sampled-attachment conflict (snapshot copy or dummy sampling) so the strict 300 s run can pass.
**Evidence:** `/tmp/nxweb-20261206-mrt-formats-gates.log`, `/tmp/nxweb-20261206-c3-default-mrt-formats{-run4,-run5,-run6,-nonstrict}.{json,log,png}`, `/tmp/nxweb-20261206-ic2b-build.log`.

## GPU — Match default texture types and render depth-only passes

**Date:** 2026-12-06
**Cause reproduced:** Two synthetic regressions reproduce the actual depth-binding and depth-attachment errors. The initial depth fixture omitted its clear argument; corrected red2 verifies the actual GPU attachment mismatch. Existing dummy caching conflates color/depth and array view dimensions, and depth-only packets take the canvas path while their pipeline expects depth.
**Change:** Key defaults by canonical WGSL type with shared view/sample classification; use 2D six-layer cube backing, initialize every color face and separate depth/float/integer views. Preserve float-white defaults; integer defaults are type-matched1 and depth defaults GPU-initialized0. Expose unbound/default-use counters; placeholders do not establish real shadow-resource correctness. Group depth-only packets separately, permit zero color targets and use their real depth attachment/sample count; only color targets enter fallback blits.
**Validation:** Six related GPU tests pass (2.1 s), including depth0.25 readback without any canvas acquisition, color/depth/array pixel[255,0,255,255], all cube faces, signed/unsigned sample types and cache separation. All43 browser gates pass (13.3 s). Same TLS/O1 wasm, strict default scene stops at159.854 s on one new MRT-format mismatch plus its command-buffer cascade (2 GPU messages, down from459). Natural stage12/task6,25808 replay draws,80/80 writes,zero pipeline errors/invalid presents,24 converted streams/23523 vertices and2 interpolation links. Unbound/default-use counters are both721. Inspected PNG stays black; no300 s/title pass. Next: retain per-slot mixed MRT formats and sparse attachment positions.
**Evidence:** `/tmp/nxweb-20261206-depth-resources-{red2,final,gates,scene}.log`.

## GPU — Preserve packed vertex data and fragment interpolation

**Date:** 2026-12-06
**Actual roots:** The bounded pipeline-state run (164.275 s) identifies NVN va1=0x08000069: stream1, offset0, signed normalized 10:10:10:2. Missing recognition wrongly guesses stream0/offset16/float32x4. The second actual shader pair has default-perspective vertex output and explicit-linear fragment input. TLS is already isolated; both errors persist independently.
**Changes:** Decode format0x69 into appended float32x4 fields in a separate GPU stream representation. Preserve original bytes/half UVs, use source stride and actual referenced indices/first/instances to bound work, and reject invalid ranges/device buffer limits with counted diagnostics. Separate source stream numbers from GPU binding indices. Include source conversion offsets/strides and both shader identities in cache keys. Shared width metadata fixes fallback and f16 byte sizes. Link only recognized matching entry-interface locations/types to the fragment's interpolation attributes; preserve operations, integer flat qualifiers, unrelated declarations, comments and explicit failures for unknown interfaces.
**Validation:** Old fallback reports stride0 instead of24; old interpolation pairing fails real GPU validation. Five focused tests pass (1.7 s), then 40/40 gates pass (14.6 s). A final actual-shaped input fixture (vec4 declarations backed by float3 positions/half2 UVs) passes two tests (1.1 s). GPU readbacks verify linear/default-perspective/centroid values [64,36,64] and SNORM endpoint pixels, 4 draws/17 vertex conversions, unchanged raw prefixes, partial last records, sparse source slot5, index7/5/6 and offset0/4 cache separation. Test-only data is synthetic.
**Actual validation:** Same TLS/O1 wasm, serial strict default `-stage-io` stops at164.022 s on new depth-resource GPU validation errors (459 including cascades). Natural stage12/task6,25441 replay draws,80/80 writes, zero pipeline/conversion errors and zero invalid presents. Actual counters show22 stream conversions/23452 converted vertices and2 interpolation links. This validates both fixes; not a300 s/title pass. Next: typed/dimensional dummy caching and depth-only pass/zero-color attachment handling, keeping missing-resource accounting explicit.
**Evidence:** `/tmp/nxweb-20261206-{vertex-layout-red,interpolation-red,stage-io-final3,stage-io-gates,vertex-actual-interface,stage-io-scene}.log`; `/tmp/nxweb-20261206-c3-default-pipeline-state.{log,json,png}`.

## Runtime — Isolate and bound kernel TLS pages

**Date:** 2026-12-06
**Cause:** The old TLS base 0x0e000000 is inside the application heap. The formerly unused 64 MiB ROM cache concealed that overlap. After removing it, thread TLS 0xe2ad000 is cleared just before NVN window 0xe2ad1e0 becomes invalid. Monotonic TLS allocation also reaches the old exception-context address.
**Change:** Reserve 0x06000000..0x06400000 between modules and SDK stacks for TLS/exception context. Stack-region GetInfo and QueryMemory agree with the reservation; heap budget and memory arena remain unchanged. Boot uses TLS slot zero, each of the existing 512 thread slots uses its own page, and reuse follows the existing join-before-reclaim path. Shared layout constants have compile-time separation checks.
**Validation:** Old constants fail the native isolation fixture. ASan/UBSan passes (1.914 s): all 513 pages, 10000 slot reuses, boot isolation, invalid-slot/undersized-memory rejection and preservation of guest-heap canaries. New header triggers 136 O1 recompilations, lifter19b2d1c2debbd372/compiler2a7b8f0202eacc86. All 36 browser gates pass (17.7 s).
**Actual scene:** Strict default stops at 154.208 s on the same two pipeline validation errors. Stage11/task3, 24961 replay draws, GPU errors zero, 80/80 writes. Present window/storage identity assertions pass with zero invalid presents. 680 thread starts use 41 unique TLS pages, range 0x6001000..0x6029000. Inspected PNG remains black; not a 300 s/title pass. Vertex layout and stage interpolation errors are now independently reproducible and remain next.
**Evidence:** `/tmp/nxweb-20261205-tls-layout-red.log`, `/tmp/nxweb-20261206-tls-layout-{green,build,gates,scene}.log`, `/tmp/nxweb-20261206-c3-default-tls-layout.{log,json,png,heap.json}`.

## FS — Report the actual host RomFS cache requirement

**Date:** 2026-12-05
**Root cause found:** Bounded heap snapshots identify FileDeviceMgr retaining 64.0007 MiB. The HLE cache-size query advertises a fixed 64 MiB, although its MountRom implementation only records mount names and all index/Range I/O uses host storage. The guest allocates the advertised bytes and keeps them in an adjusted heap. Public sead source corroborates the query→allocate→mount contract; local code/snapshots establish the actual behavior.
**Change:** Report zero required guest cache for this host backend. No guest heap/request or task/list state is changed. AOC support remains separate.
**Validation:** The new ASan/UBSan fixture fails on the old query and passes after the fix (0.925 s). It checks the 64-bit output and surrounding canaries, mounts with no cache, opens/reads/closes a synthetic RomFS file through the real HLE, and verifies missing-file/ROM-write errors. Incremental O1 build and 36/36 browser gates (12.1 s) pass; a serial strict 300 s default scene is active, including a bounded startup heap snapshot. The strict scene stops at 149.271 s on new present/pipeline errors, but naturally reaches stage 12/task 6. FileDeviceMgr is 0.000740 MiB, the 328 MiB model heap returns 0xb5a37830, and all eleven node allocations are nonnull (zero no-heap/null-iterate records). 26644 replay draws, GPU errors zero, 77/77 writes. PNG remains black. This validates the cache/heap fix, not title or 300 s acceptance. New present corruption is traced to old TLS pages inside the guest heap: thread TLS 0xe2ad000 is cleared immediately before window 0xe2ad1e0 becomes invalid. TLS relocation/reuse and two shader pipeline errors are next.
**Evidence:** `/tmp/nxweb-20261205-rom-cache-{red,green,build,gates,scene}.log`.

## Diagnostics — Bound ancestor, free-list and child-heap snapshots

**Date:** 2026-12-05
**Completed:** Optional readback records up to twelve ancestor/large-reservation heaps, at most 32 free-block headers and 32 child prefixes per heap, plus the existing bounded pointer graph. Layout offsets are verified against this binary's constructors. ExpHeap free lists are restricted to the verified vtable and start at next, not previous. Startup-root readback is opt-in with an aligned validated guest VA; no guest writes.
**Actual evidence:** Serial same-wasm ancestors (204.675 s) and children (201.649 s) runs both pass backend checks, reach natural stage 11/task 6, write 77/77 textures and report zero GPU errors. The children run records 26215 replay draws. RootHeap3088 MiB→TaskMgr2988.102→RootTask2988.026→System383.254→GameScene383.251→OpenWorldStage309.956. KingSystem2604.340 MiB holds ResourceMgrTask1619.089 MiB and OverlayArena375.091 MiB among other reservations. The thirty-two-child cap means the KingSystem child list is partial. These numbers do not establish that its resource budgets are wrong.
**Narrowing:** The 60 s startup run (backend subset passes) reads SystemManagers→FileDeviceMgr, identifying the unused 64 MiB cache advertised by the host HLE. The inspected final reservations PNG remains black; no title acceptance.
**Evidence:** `/tmp/nxweb-20261205-c3-default-{heap-ancestors,heap-children,heap-reservations,system-managers}.{json,log,png,heap.json}`.

## Runtime investigation — Placement heap request exceeds its parent

**Date:** 2026-12-05
**Verified:** Full revision 19b2d1c2debbd372/O1 build completes, followed serially by 36/36 browser gates (13.0 s) and the default scene (202.705 s). Natural stage 11/task 6, 24146 replay draws, GPU errors zero and 77/77 writes. Backend checks pass; inspected PNG remains black. No title acceptance.
**Cause narrowed:** The actual initializer requests 0x14800000 (328 MiB) from parent 0xb9a0b250, returns NULL, and forwards NULL to ModelMgr. Parent vtable 0x3bb3cf8 and name resolve to OpenWorldStage; its size at +0x40 is 0x135f4db0 (309.956 MiB), already smaller than the request. Its parent GameScene has size 0x17f405c0 (383.251 MiB). Actual constructor 0x225e0c8 stores the supplied size at +0x40. Later 11 no-heap branches again insert NULL nodes. This is not an unexecuted initializer, lost TLS slot, or fragmentation alone. The upstream budget error remains unproven.
**Next:** Read the actual ancestor heap capacities and free-block lists, then identify their budget calculations. Do not enlarge a guest heap or change the request to conceal the shortage.
**Evidence:** `/tmp/nxweb-20261205-placement-heap-{build,gates,scene}.log`, `/tmp/nxweb-20261205-c3-default-placement-heap.{log,json,png,heap.json,trace.log}`. Earlier interrupted build is retained separately and is not counted as success.

## Runtime investigation — Placement callback and missing explicit heap

**Date:** 2026-12-05
**Verified:** Temporary November artifacts are absent, so the unfinished graph run is not counted as completed. The retained wasm is rechecked with three readback tests (7.1 s) and a fresh serial 200 s default scene. All 24 bounded graph nodes read successfully. The scene reaches natural stage 11/task 6 with 27935 replay draws, 77/77 writes and no GPU errors; backend checks pass, title acceptance remains open.
**Evidence:** The Thread delegate contains this=0xb9a0b380 and callback 0x2c2fba0. PlacementMgr+0x198 is zero while its thread heap at +0x1a0 is nonzero. Actual instructions pass +0x198 to model creation. The initializer calls 0x2a52160 at 0x2c3790c, writes its result at 0x2c37910 and forwards it to ModelMgr+0x10 at 0x2c37944. This shifts investigation to explicit heap initialization; allocation failure versus an unexecuted initialization path remains unproven.
**Current gates:** First full suite has 35 passes and an R1 RomFS read timeout; isolated R1 passes (892 ms), then the unchanged full suite passes 36/36 (11.6 s). No timeout was increased. Logs: `/tmp/nxweb-20261205-readback-gates{,-r2}.log`, `/tmp/nxweb-20261205-r1-recheck.log`.
**Next:** Three bounded initialization probes (12 records each) cover request/result/forward. Full revision 19b2d1c2debbd372 rebuild is running, followed serially by full gates and a 200 s default run; any failure stops the following stage. Optional readback captures parent-heap and Thread graphs under the shared four-root limit. Logs: `/tmp/nxweb-20261205-placement-heap-{build,gates,scene}.log`. Do not substitute a heap or skip invalid nodes.
**Artifacts:** `/tmp/nxweb-20261205-c3-default-producer-graph.{log,json,png,heap.json,trace.log}`, `/tmp/nxweb-20261205-readback-check.log`.

## Diagnostics — Read the producer Thread object's selected heap

**Date:** 2026-11-30
**Completed:** Repair the existing __nxDump message path, which previously had no worker response. Read at most 64 KiB of guest VA through the existing nonfaulting mapper page by page, return owned bytes and an approximate-snapshot label, and reject invalid/unmapped ranges without changing guest state. The diagnostic scene optionally captures up to four producer Thread prefixes from dynamically parsed no-heap cell addresses; local evidence is saved as `.heap.json`.
**Validation:** Three focused browser tests pass (2.6 s), including independent physical backing across alias pages, scratch lifetime, bounded rejection and actual worker messaging. All 36 browser gates pass (12.4 s). Logs: `/tmp/nxweb-20261130-heap-readback-{focused,gates}.log`. Native wasm remains revision b0d307db9b00cb9a/O1; serial default 240 s `-producer-heap` is active.
**Actual evidence:** Default `-producer-heap` captures the 512-byte Thread prefix successfully. Its vtable is 0x3bb4800, name pointer 0x3642755 resolves statically to PlacementMgr, currentHeap is zero, and delegate at +0x100 is 0xb9a0b4c0. Virtual calc 0x226d640 invokes this delegate. A bounded 24-node/two-hop read-only pointer graph is now enabled in the next serial 200 s `-producer-graph` diagnostic, to recover the delegate closure without guest intervention.
**Not completed:** The selected Thread pointer is present but its currentHeap is empty. This alone does not establish a TLS-slot provider bug or justify default-heap substitution.
**Next goal:** Identify the Thread's task delegate and heap selection/lifetime from its actual object and corresponding static code.

## Runtime investigation — Null nodes in the calc-entry list

**Date:** 2026-11-30
**Verified:** Snapshot-enabled default run completes 242.254 s with natural stage 11/task 6, 25105 replay draws, 77/77 writes and zero GPU errors. Two separate approximate samples show the active calc worker at runtime PC 0x2566684/LR 0x2852720 with x0=x20=0, node offset x22=0 and sentinel x24=0xb1259de8. The sentinel has both links zero but count 11. Main and another calc worker wait for completion. This supports a null-node traversal that never reaches its sentinel, independently of the finished load task.
**Static evidence:** 0x2569624/28 initialize self-links. The node producer either receives a 0x68-byte allocation result at 0x2573f40 or explicitly produces NULL at 0x2573fc8 when no heap is selected; 0x2573f90/94 then insert without checking it. Actual null provenance is not yet proven. No list repair, forced task completion or node skipping is introduced.
**New actual evidence:** The initialized sentinel starts with self-links. Producer tid 575 takes the explicit no-heap branch 11 times (selected TLS thread heap cell 0xb9a37a10 is zero), inserts NULL 11 times, and never enters the allocation-result branch. The first insertion replaces the sentinel self-link; later ones retain zero links. Calc worker tid 7 then enters the null traversal. This proves a missing selected heap, not an allocator failure for the 0x68-byte node. Correct heap-selection/lifetime semantics remain to be identified; no fallback heap is fabricated. The full run completes 244.211 s, stage 11/task 6, 24728 replay draws, GPU errors zero, 77/77 writes, fmt49=63/fmt2a=105. The backend subset passes while title acceptance stays open. Evidence: `/tmp/nxweb-20261130-c3-default-calc-node.{log,json,png,progress.jsonl,trace.log}`.
**In progress:** Five bounded read-only lifter probes cover initialization, allocation, missing heap, insertion and null traversal. Full three-module relift/O1 build succeeds with 136/136 compilations, revision b0d307db9b00cb9a/compiler 63bb5ca186165810, preserving prior caches. All 34 browser gates pass (10.5 s), `/tmp/nxweb-20261130-calc-node-gates.log`. The completed strict default run distinguishes missing current heap from allocator failure. Next: trace the producer thread heap selection/lifetime before changing runtime semantics.
**Evidence:** `/tmp/nxweb-20261130-c3-default-thread-snapshot.{log,json,png,progress.jsonl,trace.log}`, `/tmp/nxweb-20261130-calc-node-build.log`.

## Diagnostics — Capture late scene waits without guest intervention

**Date:** 2026-11-30
**Completed:** Optional `traceStacks=1` invokes existing main backtrace/thread exports at 180 s and at least 30 s apart, capped at eight samples. The new v1 thread-snapshot export copies 39 u64 fields to scratch with individual atomic reads; it is an approximate sample while guest threads keep running. JS immediately owns its copy, walks at most 16 frames through the existing nonfaulting guest-to-physical translation byte by byte, and records at most eight active threads' bounded register-memory prefixes. Default diagnostics remain off; no guest state changes or instruction probes are added.
**Validation:** Current O1 native relink succeeds with 0/136 parts rebuilt, revision 8001fbaecf905caa/compiler 63bb5ca186165810. All 34 browser gates pass (10.4 s), including scratch ownership, an aliased frame spanning unrelated physical pages and a cyclic-frame bound. Logs: `/tmp/nxweb-20261130-thread-snapshot-{build,gates}.log`.
**Serial scene:** Final-array-guards `-array-layers-serial` completes 244.304 s at natural stage 11/task 6 with 25602 draws, 77/77 writes and zero GPU errors. The inspected PNG remains black; fmt49=63/fmt2a=102 are explicitly unsupported. Main backtrace is 0x284f34c→0x1e1cee0; static analysis proves three named calcEntryJob1/2/3 submissions followed by 0x23a03d0 waiting, without evidence of an input wait. Evidence: `/tmp/nxweb-20261130-c3-default-array-layers-serial.{log,json,png,progress.jsonl,trace.log}`.
**Capability result:** The synthetic BC volume fixture passes (1.1 s): exact RGBA16_UINT shadow rendering/copyback preserves mip-0 block neighbors and a neighboring depth slice, while the final mip 5 also reads back 128. Expected red channels [64,128,0,128], zero GPU errors. No production BC render-target path is enabled. Log: `/tmp/nxweb-20261130-bc-volume-capabilities.log`.
**Not completed:** The cause of the calc wait and title/Great Plateau acceptance remain open. Snapshot-enabled default 240 s `-thread-snapshot` is active, serially.
**Next goal:** Capture worker register/frame/list state, then correct the demonstrated task or resource failure. Integrate BC shadows separately after retaining this capability evidence.

## GPU — Bound constant array layers from uploaded uniform varyings

**Date:** 2026-11-30
**Completed:** A bounded analysis follows literal/canonical UBO layer inputs through constant vertex varyings and accounted sampler-only fragment uses. Union every possible vertex component write, read the actual uploaded uniform snapshot, and reduce only the view's upper layer count. Preserve the base layer and shader index. Unknown writes, queries, arithmetic, layout changes, pointer escape and noninteger runtime values retain the full view. Three actual shader pairs resolve to VS UBO offsets 56/64/48 without program-specific matching.
**Validation:** Old replay reproduces the GPU usage-scope error. New pixel readback is [64,96,96] for view ranges [0,1]/[0,2]/[1,1], including guest-memory mutation after upload. The first negative suite exposed a nested-index regex hole; balanced index scanning repairs it before the real run. Fourteen negatives include parenthesized assignments and pointer escape. Final serial gates: 32/32 pass (10.2 s), `/tmp/nxweb-20261130-array-layer-final2-gates.log`.
**Actual run:** Default `-array-layers` completes 242.070 s with exp=0, natural stage 11/task 6, 24999 replay draws, 77/77 writes and zero GPU/pipeline/unreflected/upload/inline failures. The strict backend subset passes. A 3.7 s guard regression accidentally overlapped the long run around 180..190 s; guards were also added after startup. This is functional evidence only, requiring a fresh serial final-version run for stability/performance conclusions. Evidence: `/tmp/nxweb-20261130-c3-default-array-layers.{log,json,png,progress.jsonl,trace.log}`.
**Not completed:** The inspected PNG remains black. Guest draws/presents stop at 28681/16124 after about 180 s while CPU steps advance. Main and tid 7 wait on runtime VA 0xad7e36d8, word 1; tid 36 is idle after task completion. BC4 block targets, norm16 and title/Great Plateau acceptance remain open.
**Next goal:** Capture the new late wait's call chain and creator/signal path on a serial run; continue the remaining format work using actual resource evidence.

## GPU — Bound implicit sampling views by actual sampler clamps

**Date:** 2026-11-30
**Completed:** The repaired sampler objects expose the first array conflict precisely: sampler 116 reads only LOD 2, but its view includes mip 3 being written. Account for every texture reference as textureSample/Level/Bias/Grad, then use the actual cached sampler's finite LOD maximum to bound the view when explicit data flow is unknown. Keep the original base mip, shader expressions and layer range. Queries, loads, aliases, comparison and anisotropic cases retain full views; known explicit LODs can still produce tighter bounds. Diagnostics distinguish an upper bound from an evaluated explicit LOD.
**Validation:** The old JS reproduces the same array scope error. New GPU cases sample integer LOD 1 and fractional LOD 0.5 while writing mip 2; readback is 128/96 with read views mip 0..1. Existing 3D fractional cases and query/load/alias rejection pass. All 30 browser tests pass (10.3 s) on the same f697d88 native wasm. Logs: `/tmp/nxweb-20261130-sampler-mips-{red,green,gates}.log`.
**Actual run:** Strict `-sampler-mips` fails at 126.285 s, stage 8/task 6, 8702 draws and six GPU messages. The original R16F mip-3 case now uses read mips 0..2 correctly; first failure moves to a 64-square RGBA8 array layer-1 overlap, with later RGBA8/R16F array conflicts still present. Evidence: `/tmp/nxweb-20261130-c3-default-sampler-mips.{log,json,png,progress.jsonl,trace.log}`.
**Not completed:** Different-layer feedback, BC4 block views, norm16 and title acceptance.
**Next goal:** Prove constant array-layer ranges using actual uploaded UBOs.

## Runtime — Preserve copied sampler-builder values in guest storage

**Date:** 2026-11-30
**Completed:** A real-dispatcher regression proves that the address-keyed sampler table loses copied builders: minFilter 3 and LOD 2..3 become defaults after copy/Initialize/Register. Store the compact parameters in guest object memory, preserving the builder device and copied values. Builder state occupies 48 of its 96 reserved bytes; initialized sampler state occupies 44 of 48. Getters, comparison/finalization and registration consume owned values; registration freezes its own copy. Parameter snapshot reads use the registration lock. No guest state intervention or lifter change is introduced.
**Validation:** Eight ASan/UBSan tests pass (17.059 s), including copied-source reuse, parameter readback and a canary after the sampler allocation. Logs: `/tmp/nxweb-20261130-sampler-copy-{red,green}.log`.
**Build/gates:** Current O1 relink succeeds with 0/136 parts rebuilt (lifter 8001fbaecf905caa, compiler 63bb5ca186165810); the locked snapshot getter passes its focused regression (2.409 s). All 28 browser tests pass (10.5 s). Logs: `/tmp/nxweb-20261130-sampler-{build-final,gates}.log`, `/tmp/nxweb-20261130-sampler-copy-final.log`.
**Not completed:** Real sampler/array-feedback verification is pending in strict default 240 s `-sampler-copy` (exp=0, 10 s progress, 30 s optional stall limit). The preceding `-array-state` fails at 130.256 s with stage 8/task 6, 8677 draws, 77/77 writes, 22 GPU messages covering the same two array roots. Actual cached samplers remain minFilter 4, LOD 0..32. BC4 targets are explicitly encoded through RGBA16_UINT block views; unsupported norm16 targets remain separate.
**Next goal:** Verify the new binary, observe actual sampler parameters, and correct the first remaining array-range conflict using that evidence.

## GPU — Record array-feedback inputs and normalized-16 limits

**Date:** 2026-11-29
**Completed:** Record the actual cached host sampler descriptor (NVN min filter, host min/mag/mip filters and LOD clamps) with bounded feedback notes. Failed render targets retain bounded descriptor/view evidence. This supplies the next array-mip/layer investigation without guessing from IDs.
**Capability result:** The adapter advertises texture-formats-tier1, but RGBA16_UNORM is unfilterable. An attempted production mapping fails with a Float/UnfilterableFloat layout mismatch and is withdrawn. The dedicated capability test verifies raw normalized pixels [255,128,64,255], native attachment pixels [64,128,255,255], and the expected filtering-layout rejection inside an error scope. No production format mapping or reduced-precision fallback is enabled.
**Validation:** All 28 browser tests pass (9.9 s) on the current d20ae96 native wasm. Logs: `/tmp/nxweb-20261129-norm16-{red,mapping-failed,capabilities}.log`, `/tmp/nxweb-20261129-array-diagnostics-gates.log`.
**Not completed:** Array feedback, unsupported fmt2a/fmt49 targets and title acceptance. Default `-array-state` is running with sampler/target evidence, 10 s progress and a 30 s optional stall limit.
**Next goal:** Check actual array sampler/view ranges, then implement a bounded, verified correction for the first remaining conflict.

## Runtime — Release snapshot locks before proxied logging

**Date:** 2026-11-29
**Completed:** Preserve a stack copy of the diagnostic draw packet, publish/release the reference lock, then log. Pthread stdio can proxy to the JS worker; its snapshot reader must be able to acquire the lock while servicing that callback. A real-reader reentry regression times out after 3 s on b1d9548 and passes after the fix. The diagnostic scene can optionally stop and record a failure when watchdog/draw/write activity remains unchanged for 30 s.
**Validation:** Seven native ASan/UBSan tests pass (13.410 s), the current O1 wasm relinks with 0/136 parts rebuilt, and 27 browser tests pass (9.4 s). Logs: `/tmp/nxweb-20261129-inline-lock-{red,native,build,gates}.log`.
**Not completed:** The original `-inline` run is explicitly interrupted (exit 130): only 10..210 s progress/trace survive, no final JSON/PNG. Its unchanged stage 5/task 6 and draw counts from 120 s do not validate uniform sampling. New default `-inline-lock` finishes early with a strict GPU failure at 132.252 s, naturally stage 8/task 6, 8699 draws and 77/77 writes. Inline failures/unreflected/upload/write failures are zero. Actual mip 1..5 reads now retain LOD 0/1/2/3/4 in separate immutable versions (1850/1898/1922/1934/1940). The old R8 volume and 1D/2D errors do not recur. Remaining: 34 GPU messages for R16F/RGBA8 array feedback, unsupported targets fmt49=63 and fmt2a=23; screenshot remains black. Evidence: `/tmp/nxweb-20261129-c3-default-inline-lock.{log,json,png,progress.jsonl,trace.log}`.
**Next goal:** Verify the repaired default path beyond the previous lock stall, then isolate remaining resource-usage failures.

## Runtime/GPU — Preserve inline uniform versions for each draw

**Date:** 2026-11-29
**Evidence before fix:** Strict default `-uniform-length` fails at 132.202 s, stage 7/task 3, 3233 draws, 77/77 writes, two GPU messages for the R8 volume overlap and cascade. After the byte-count fix, capture-time LODs for mips 1..5 are exactly 0/1/2/3/4, while asynchronous replay uploads the final 4 for every draw. Shader keys match. This proves ordered update lifetime, independently of the already corrected ABI.
**Completed:** Immutable inline UBO images share 256-byte pages. Draw slots retain the current version; Finalize and ring reuse release references. Changed CPU pages refresh before capture too. A locked export copies a retained draw's uniform to scratch; JS owns a detached copy before replay and includes its version in the upload-cache key. Packet layout stays unchanged; new exports are additive and old modules remain supported. Draw reservation/publication now checks the exact expected sequence. Ordinary CPU-only buffers and inherited secondary command streams remain separate scope.
**Validation:** Old replay reads 191 for both same-address draws; the new actual-GPU test reads 64 then 128 in one pass/cache. Seven native ASan/UBSan fixtures pass (13.252 s), covering retained versions after Finalize, subranges crossing pages, CPU writes, 2048-slot wrap, stale-sequence rejection and page sharing. NVN 1D lookup storage is separately represented as height-one 2D, matching the local native backend and translated shader declarations; its pixel regression fails before and passes after the change.
**Build/gates:** O1 relink succeeds with 0/136 parts recompiled (lifter 8001fbaecf905caa, compiler 63bb5ca186165810). All 27 browser tests pass (9.5 s). Strict default 240 s run `-inline` is active with 10 s progress capture.
**Actual run:** `-inline` stalls at stage 5/task 6 with unchanged guest draw count 2132 and replay draws 1813 from 120 s onward. No LOD feedback is captured, so GPU-error count zero is not acceptance. New draw logging holds obj_lock while wasm pthread stdio can proxy to the JS worker; a concurrent snapshot export spins on that lock, preventing proxy service. Native tests do not exercise that proxy. Preserve this failed/interrupted run, copy the diagnostic packet under the lock, then release the lock before logging and rerun.
**Not completed:** Actual LOD/presentation verification and title acceptance remain open.
**Next goal:** Verify per-draw LODs in the default run, then isolate the next actual GPU usage failure.
**Evidence:** `/tmp/nxweb-20261129-inline-{red,green,native-final,build}.log`, `/tmp/nxweb-20261129-one-row-{red,green}.log`, `/tmp/nxweb-20261129-c3-default-uniform-length.{log,json,png}`.

## Runtime — Use the actual byte count for inline uniform updates

**Date:** 2026-11-29
**Completed:** UpdateUniformBuffer incorrectly copied the buffer capacity (a2), treating the update byte count (a4) as alignment. The real-dispatcher regression reproduces corruption outside a 16-byte update of a 512-byte buffer. Copy only a4 bytes, validate offset/count against a2, retain zero-length no-op behavior and report invalid spans with bounded diagnostics.
**Validation:** All six native ASan/UBSan fixtures pass (10.564 s); current O1 relink succeeds with 0/136 parts recompiled; all 25 browser tests pass (9.4 s). Logs: `/tmp/nxweb-20261129-uniform-length-{red,green,build,gates}.log`.
**Not completed:** Ordered lifetime of inline updates remains separate from this byte-count fix. Strict default 240 s run `-uniform-length` is active; title acceptance remains open.
**Next goal:** Compare real task progression, uploaded uniforms and remaining GPU failures after eliminating the over-copy.

## GPU — Upload volume slices correctly and present the actual window

**Date:** 2026-11-29
**Completed:** The decoded volume image stride now counts rows in one depth slice, while its source plane still contains all slices. Mip deswizzling checks the end of the owning layer rather than a full layer beyond each mip start. Real presents export the immutable window descriptor serial; replay uploads/reuses that exact image and avoids treating the last offscreen volume as a 2D canvas image. Legacy modules without the present API retain compatible 2D/cube attachment fallback. All guest offscreen draws remain encoded.
**Validation:** Old JS reproduces both actual errors: 3D/2D blitter binding mismatch and undersized RGBA8/RGBA16F volume uploads. New tests read the correct last-slice pixels from three mips in both formats, and green window pixels independently of the blue volume target. Native snapshot getter assertion and all five ASan/UBSan fixtures pass (8.832 s); current O1 wasm relinks with 0/136 parts rebuilt; all 25 browser tests pass (8.9 s).
**Actual run:** Strict default `-cb-volume` fails at 130.205 s, naturally reaching stage 8/task 6, 9769 draws, 77/77 writes and zero unreflected/upload/write failures. 48 GPU messages cover three new roots: R16F array feedback, RGBA8 array feedback and a 1D image bound as 2D. The old volume-upload/blitter errors do not recur; screenshot remains black. Draw-time LODs at one reused UBO are 8/4/2/1/0.5, but replay uploads 0 with identical shader keys. Separately, static comparison proves UpdateUniformBuffer copies bufsz (a2) instead of n (a4), corrupting bytes beyond the requested update. Correct that proven ABI bug before addressing command-order inline snapshots. Evidence: `/tmp/nxweb-20261129-c3-default-cb-volume.{log,json,png,progress.jsonl,trace.log}`.
**Evidence:** `/tmp/nxweb-20261129-volume-{present,stride}-red.log`, `/tmp/nxweb-20261129-volume-present-green.log`, `/tmp/nxweb-20261129-cb-volume-{native,build,gates,scene}.log`.

## GPU — Bound explicit LOD views using uploaded uniform data

**Date:** 2026-11-29
**Goal:** Resolve the proven R8 volume sampling/write overlap after natural default loading completion.

**Completed:** The real PS has one explicit-LOD sample, sourced from c3 vec4[15].x (byte offset 240). A bounded analyzer accepts only literal values or unambiguous immutable-let chains ending in canonical vec4-f32 uniform arrays with constant indices. Queries, other texture uses, mutable/ambiguous names and dynamic indices retain the full view. Read LOD from the bytes actually copied into the GPU uniform buffer, including its known zero tail; read clamps from the actual cached sampler descriptor. Keep the original base mip and shader arguments, reducing only the upper view extent. No texture replacement/copy, draw skip or guest-state write is introduced.

**Validation:** Old JS reproduces the actual same-scope error in a minimal 3D mip-generation regression; the existing 21 tests pass on the independently compiled O1 wasm. New regression reads **[64,128,96]** for LOD 0, 1 and 0.5 into separate writable mips, even after guest UBO mutation and subsequent sampler-state changes. Six unknown/query cases remain unresolved conservatively. All **23 browser gates/regressions pass (8.8 s)**. Logs: `/tmp/nxweb-20261129-lod-{red,green,gates}.log`. The actual cached PS's LOD source is independently recognized (`/tmp/nxweb-20261129-lod-analysis-local.log`).

**Actual default run:** `-lod-o1` fails early at 126.116 s: natural stage 6/task 6, 3053 draws, 77/77 writes, zero upload/unreflected/write failures. Uploaded LOD is 360 with sampler clamps 0..32, so full six-mip views are correctly retained; the real overlap remains unresolved. Also exposes a 3D-to-2D canvas blit and RGBA16F volume image-stride error. No title acceptance. Evidence: `/tmp/nxweb-20261129-c3-default-lod-o1.{log,json,png,progress.jsonl,trace.log}`.
**Next goal:** Check actual uploaded LODs/clamps, natural task completion and zero GPU/write failures in the real run; preserve unsupported BC4 attachment accounting.

## Runtime — Isolate command-buffer state throughout its lifetime

**Date:** 2026-11-29
**Completed:** A real-dispatcher regression reproduces the old 64-object cap silently aliasing CB0; Finalize was unimplemented. Replace the fixed table with locked hash buckets owning one state per live object. Initialize resets a reused object and Finalize releases it. Draw packet layout is unchanged.
**Validation:** 1024 distinct programs/UBOs, finalized-object reuse and four concurrent creators pass. All five native fixtures pass under ASan/UBSan (8.832 s). The current O1 wasm relinks successfully with 0/136 parts recompiled. Logs: `/tmp/nxweb-20261129-cb-state-red.log`, `/tmp/nxweb-20261129-cb-volume-{native,build}.log`.
**Not completed:** Causality between the old cap and the actual uploaded LOD 360 remains unproven. Title and playable-scene acceptance remain open.
**Next goal:** Run the browser gates and default scene with draw-time uniform/program evidence.

## Build — Isolate objects by compiler flags and header contents

**Date:** 2026-11-29
**Goal:** Make optimization/toolchain comparisons use the intended compiled objects while preserving older caches.

**Completed:** A fixture of the real build script with dummy local inputs/compiler reproduces the old bug: switching O0 to O1 compiles 0/3 required parts. Object cache identity now includes actual compiler flags, compiler identity, EMCC_CFLAGS and local header content hashes. Content changes are detected independently of timestamp precision; reverting flags/header contents selects the matching preserved cache. Compiler arguments are passed as quoted positional parameters.

**Validation:** The integration fixture covers optimization changes, compiler changes, header changes, reverting each and preserving prior objects. Log: `/tmp/nxweb-20261129-build-cache-matrix.log`. Actual O1 build succeeds with 136/136 parts recompiled in cache 63bb5ca186165810, lifter 8001fbaecf905caa; wasm is approximately 341 MiB. The existing 21 browser gates pass. The expected 3D-feedback regression remains red on the old JS. Logs: `/tmp/nxweb-20261129-{optimized-build,lod-red}.log`. The O0 baseline JS/wasm/data is copied with SHA256 verification to `build/wasm/revisions/8001fbaecf905caa/O0/`.

**Not completed:** Later-stage O1 runtime/semantic/performance verification; size alone is not a performance result. Default optimization remains O0.
**Next goal:** Finish the isolated default O1 run while independently validating the disjoint-mip sampling repair.

## A17 — Measure bounded MapUnit initialization loops

**Date:** 2026-11-29
**Goal:** Distinguish active resource initialization from a persistent default loading stall after commits d9351b3 and 7bba823.

**Completed:** The current active path references MapUnit load-start/MainField. Static loops at runtime VA 0x2776b78..0x2776c10 advance group index against resource+0x14, decrement each group's item count and advance 0x20-byte entries; nested 0x27a9d10 decrements a separate count with 0x88-byte records. Added three bounded read-only `[mu]` probes for group, sampled remaining items and completion through the prescribed probes.json workflow. Diagnostic scene runs can now write periodic `.progress.jsonl` snapshots and print live counters, with no guest state changes.

**Validation:** Fresh revision 8001fbaecf905caa builds successfully with 136/136 parts recompiled. Current browser gates/GPU regressions pass 21 tests; the first strict default 300 s session is interrupted: only 30..180 s progress JSONL remains, without final JSON/PNG. The 150 s snapshot reaches the 20-group exit for runtime resource VA 0xb1f4db40 on tid36. This exit does not finish the outer resource loop or guest task. Preserve that boundary and rerun the same build with incremental probe/thread traces as `-mapunit300r2`. Logs: `/tmp/nxweb-20261129-mapunit-{build,gates,scene}.log`.

**Real default result:** `-mapunit300r2` proves natural completion with exp=0 and swb=0: tid36 stores task status 5 at runtime PC **0x2c4aed8**, then status 6 at **0x2c4afb0**, physical task-status address 0xb5101430. Watchdog reaches **stage 6 / task 6**. `[mu]` has 160 group / 200 item records (both capped) and 80 group-exit records (not capped). The strict run still fails early at **233.768 s** with 3350 draws, support 6700, bound 3403, 77/77 writes applied, zero unreflected/upload/write failures. A 32-cubed R8 texture is sampled through all mips while mip 1 is writable, producing one root validation error and one cascade. `renderTarget=63` / BC4 remains recorded. This is not a completed 300 s soak or title acceptance. Evidence: `/tmp/nxweb-20261129-c3-default-mapunit300r2.{log,json,png,progress.jsonl,trace.log}`.

**Not completed:** Title progression and the sampling/attachment view overlap. The actual PS has one explicit-LOD sample from c3 vec4[15].x. Read actual UBO/sampler bounds before restricting views; do not mask a true feedback read. Stack-word scans remain samples, not validated frame-pointer call chains.
**Next goal:** Complete fresh revision 8001fbaecf905caa, run gates, then observe a bounded later default run with actual item/group progress and strict GPU/write/present checks.
**Evidence:** `/tmp/nxweb-20261129-mapunit-build.log`; `tools/lifter/probes.json` and `tests/browser/zz_c3_uniform_scene.spec.mjs`.

## C3 — Freeze deferred texel-write descriptors and publish complete records

**Date:** 2026-11-29
**Goal:** Resolve the asynchronous WriteTexture extent error exposed after the CPU sampling-loop fix.

**Completed:** A minimal old-source regression reproduces a deferred array write resolving a reused guest object as an unrelated 128x128 single-layer texture. The real-dispatcher native fixture also rejects the old view-field decoding. Write records now retain immutable descriptor serials in their former padding word, keeping the 72-byte layout. Version 2 uses a release-published per-slot sequence; the JS reader waits for completion and never resolves a missing v2 serial through a reused pointer. View mip/layer decoding shares the existing canonical decoder. Texture-store identity and creation retain physical dimension, depth and mip count. Per-block-row repacking preserves independent image padding, with existing format conversion reused. Invalid descriptors/regions/data get bounded diagnostics and fail strict scene checks; regions are never clipped to hide a mismatch.

**Validation so far:** Real dispatcher/window/view/allocation fixtures pass **4 tests under ASan/UBSan (8.015 s)**; the first six related browser regressions pass (2.0 s). Additional GPU coverage checks incomplete publication, storage shape collisions, array mip/layer pixels and BC3 block rows with image padding that is not an integer multiple of row stride. Relink succeeds with revision `d5aa58438ca5d552` and 0/136 parts recompiled; current browser gates/regressions pass **20 tests (9.4 s)** (`/tmp/nxweb-20261129-write-gates.log`). The updated legal array/view native fixture passes again (2.003 s). The strict default `-writes` run fails early at 89.585 s with GPU errors=0 but two explicit `textureWriteTarget` failures, both NVN 1D arrays (target 3). 35/37 writes applied; the failure is not hidden. The pinned native backend represents these as one-row 2D arrays with layer count in the NVN height. Added that representation, corrected decoded height, and added a three-layer GPU readback case. Current full gates/GPU regressions pass **21 tests (9.7 s)** (`/tmp/nxweb-20261129-write-array-gates.log`); the strict default `-write-array` run completes 152.638 s: 1803 draws, support 3606, bound 1803; **76/76 writes applied**, no GPU/pipeline/unreflected/upload/write errors or skip reasons. Real-present and target-dimension checks pass. Overall scene acceptance still **fails** at stage 4 / task 3 with a black screenshot. Tid36 has progressed into resource initialization, active at 0x27ac7a4 / 0x27ae9ec / 0x27aa640 / 0x2a04520 / 0x27af98c / 0x27add9c; stack samples include 0x27a9db4 -> 0x2776be8 -> 0x1f5cea4 -> 0x1e16138. Evidence: `/tmp/nxweb-20261129-c3-default-write-array.{log,json,png}`.

**Not completed:** Complete loading/title acceptance. Deferred source-byte lifetime still needs separate verification if callers reuse source buffers before the replay consumes them.
**Next goal:** Commit the validated write milestone with the negative scene result, then inspect the resource-initialization loop bounds and progress fields before a later default run with progress snapshots. Elapsed time alone remains insufficient evidence.
**Evidence:** `/tmp/nxweb-20261129-write-{red,native-red,green,native-green}.log`; `tests/browser/texture-write-snapshots.spec.mjs`.

## A17 — Correct BFXIL destination bits in the active random-sampling loop

**Date:** 2026-11-29
**Goal:** Resolve the default stage 4 / task 3 completion stall without changing guest task state.

**Completed:** Rechecked the latest default trace: scene-job tid36 passed unit polling (`[tx]`/`[tx2]`) and remains active, not waiting, at runtime VA 0x29ec620..0x29ec9c0 / caller 0x29eae34. The emitter incorrectly uses a shifted destination mask for BFXIL. The actual `bfxil w13,w12,#9,#23` must insert into low 23 bits, preserving the floating-point exponent. Its caller rejects duplicate samples and retries without advancing its count. This supplies a concrete CPU-level hypothesis for the nonreturning job, pending real-game validation.

**Validation so far:** New independent Unicorn comparisons fail on old source: **1632/2501 pass, 869 fail**. Includes 32/64-bit boundaries, overlapping/zero registers, BFI control cases and random-float mantissa construction. Corrected the BFXIL mask; new source passes **2501/2501** (`/tmp/nxweb-20261129-bitfield-green.log`). Full three-module revision `d5aa58438ca5d552` rebuild succeeds (136/136 parts recompiled); the actual generated mantissa path now uses 0x7fffff. Existing arithmetic/memory 19/19, FP 20/20 and scalar conversion 1132/1132 pass. Current wasm passes **18 browser gates/regressions (8.2 s)**. The strict default run (exp=0, additional stage>4 assertion) **fails early at 126.499 s**: 1261 draws, support 2522, bound 1261; one asynchronous GPU WriteTexture error tries to write 64x64x16 into a 128x128x1 BC3 texture. Stage remains 4/task 3. Crucially tid36 has left the old sampling loop (`[cp]` no longer hits), reaching later resource work at 0x2ad0328 / 0x227fbe8 and waits. This verifies removal of that CPU livelock, not complete loading/title acceptance. Evidence: `/tmp/nxweb-20261129-c3-default-bitfield.{log,json,png}`.

**Not completed:** Real default loading/title progression. No guest state workaround is part of this fix.
**Next goal:** Preserve this independently validated CPU milestone, then investigate delayed WriteTexels identity: records retain a reusable texture pointer instead of a descriptor snapshot, view offsets are stale, and count is visible before payload completion. Add a reproduction and bounded diagnostics before accepting the next strict startup run.
**Evidence:** `/tmp/nxweb-20261129-bitfield-red.log`, `/tmp/nxweb-20261129-c3-default-window-submit.log`; `tests/differential/test_bitfield.py`.

## C3 — Preserve real window identity and return Acquire success correctly

**Date:** 2026-11-29 (morning)
**Goal:** Replace the proven registry heuristic that redirects a real RGBA8 window present to a similarly sized RGB10A2 loading/UI texture.

**Completed:** Copy the caller's texture array into the opaque window builder, freeze actual object descriptor serials at WindowInitialize, and resolve present only through that window/index. Remove registry/format/size guessing. Preserve copied builders, expose related getters/interval/finalize and cycle indices per window. Correct both Acquire APIs: SUCCESS=0, NATIVE_ERROR=1; the old HLE returned 1 on its nominal success path. No guest scene/task state is forced.

**Validation:** A native ASan/UBSan fixture compiles the real NVN dispatcher and verifies caller-array/builder reuse, an RGB10A2 1280x720 decoy, two/four-buffer indices, both success returns and finalized-window failure. All runtime regressions pass **3 tests (5.84 s)**, including 233 allocation/decoder descriptors and copied views; shader reflection passes 3 tests. Wasm link succeeds with 0/136 parts rebuilt. Restricted filesystems required atomic staged input copies and a workspace compiler cache seeded from the installed SDK; no external input/cache files were modified.

**Current browser checkpoint:** Permissions are restored. Local listening and the independent Chrome check pass; current-source official/GPU regressions pass **17 tests (9.7 s)** (`/tmp/nxweb-20261129-window-restored-gates.log`). The first strict real-game check and its follow-up are recorded below.

**First real-game check and additional repair:** `-window` verifies all eight recorded presents against actual early texture/pool records: stable indices 0/1, serials 1/2 and 1920x1080 RGBA8 storage 0x111cd000 / 0x11a3d000. The strict run still fails at 95.59 s (503 draws, stage 4 / task 3), with one destroyed IOSurface/canvas texture submitted. `render` awaited asynchronous target readback before submitting its canvas encoder. A real HTML-canvas regression reproduces that exact failure on the old source. Submit the frame before readback; the probe now also sees current-frame writes. Expected GPU pixels `[64,128,255,255]`; all **18 browser gates/regressions pass (8.4 s)**. The strict 150 s `-window-submit` rerun **passes**: elapsed 152.589 s, 1815 draws/frames, support 3630, bound 1815, zero unreflected/upload/GPU/pipeline errors, empty skip reasons and no invalid initial dimensions. All eight present identity records remain correct. Screenshot is still black at stage 4 / task 3, so this is not title/G3/R6 acceptance. Evidence: `/tmp/nxweb-20261129-c3-default-window-submit.{log,json,png}`. Evidence: `/tmp/nxweb-20261129-{canvas-red,canvas-gates}.log`, `/tmp/nxweb-20261129-c3-default-window.{log,json,png}`.

**Not completed:** Title/scene acceptance. The earlier managed environment denied localhost listen (EPERM), and an independent no-server Chrome launch aborted before assertions. Those earlier failures were environment failures. The interrupted `-layout600` session produced no final JSON/PNG and is not a stability result. Repository write access is restored; the verified window/present lifetime checkpoint is committed with existing local diagnostics preserved.
**Next goal:** Investigate the default stage 4 / task 3 loading gate using the existing A17 static chain and current evidence. Correct present identity does not advance guest loading. Later exp23 runs may gather 32-cubed R8 feedback/BC4 attachment evidence, but do not qualify as default startup acceptance; do not force guest scene state.
**Evidence:** `/tmp/nxweb-20261129-window-{native,runtime-all,shader,gates}.log`, `/tmp/nxweb-20261129-present-build.log`, `/tmp/nxweb-offline-launch.log`; `tests/runtime/test_nvn_window.py`.

---

## C3 — Allocation and replay must use the same texture footprint

**Date:** 2026-11-29
**Goal:** Remove the measured block-linear allocation/decoder range disagreement after the scalar conversion repair (`2a4484e`).

**Completed:** The real first-frame trace initializes two non-linear 1920x1080 RGBA8 targets (flags 1), allocates 16,588,800 bytes and places the second at 8,294,400. The existing JS block-linear footprint needs 8,847,360 per target, overlapping the next range by 552,960 bytes. This proves inconsistent storage ranges, not the sole cause of the black screen. Replace C's fixed pixel-times-four queries with format/block/GOB/mip/layer/linear/packaged/minimal calculations from copyable guest state. Include physical MSAA sample width in JS sizing. Preserve MIT/zlib provenance and bounded unsupported-format/sparse diagnostics.

**Validation:** **233 C/JS descriptor footprints agree** under native ASan/UBSan, including the two real target dimensions, all format IDs, 1D/3D/array/cube, mips, BC/ASTC, linear, packaged/minimal and 2/4/8x samples. Together with copied-view regression: 2 tests pass (4.2 s). Incremental three-module build succeeds without relift; **17 browser gates/regressions pass (8.3 s)**. Snapshot retains the first eight initializations to distinguish early window allocations from later UI copies.
**Real-game result:** Default 150 s passes: 1904 draws, 3808 support bindings, 1904 guest uniforms, zero unreflected/upload/GPU failures and no replay reasons, stage 4 / task 3. Both actual early RGBA8 window textures initialize at 1920x1080; offsets are 0 and 8,847,360, pool length 17,694,720, now matching the physical footprint. No invalid initialization remains. Screenshot is black, not a title. Evidence: `/tmp/nxweb-20261129-c3-default-layout.{log,json,png}`.

**Not completed:** Sparse tile padding, CPU MSAA resolve, title/A17 and the later 3D read/write conflict. A new present identity defect is proven: the same window texture changes from its actual 0x111cd000 / 1920x1080 to unrelated RGB10A2 loading/UI storage after registration; the format/size fallback must be removed. The `-layout600` later-stage run was interrupted without completed evidence.
**Next goal:** Browser gates, default 150 s allocation verification, then strict later-stage evidence.
**Evidence:** `/tmp/nxweb-20261129-layout-{native,build,gates}.log`; `tests/runtime/test_nvn_layout.py`; `third_party/nvn-layout/UPSTREAM.md`.

---

## R2 / C3 — Scalar SIMD conversion corrupts display dimensions

**Date:** 2026-11-29
**Goal:** Repair the measured CPU translation error producing zero-size window textures, then validate actual descriptors and rendering.

**Completed:** Default-path 150 s strict evidence passes (1787 draws, 3574 support bindings, 1787 guest uniforms, zero unreflected/upload/GPU errors), still stage 4 / task 3 and no title. Bounded HLE logs show zero dimensions supplied by guest at `0x22593c0`, `0x2289e2c/40`; no dimension fallback was enlarged. Static tracing reaches the 1280x720 initializer at `0x1e56444..5c`, integer bits loaded through S registers at `0x1e550e8`, and scalar `scvtf` at `0x1e55100/104`. The old emitter converts the source's interpreted float value to int64, producing zero, instead of converting the integer bits to float. The same source-width bug affects UCVTF; scalar SIMD-destination FCVT also incorrectly writes floating values instead of integer bits.

**Implementation / validation:** Correct S/D integer source bits and width, fixed-point scaling, scalar result clearing and saturating rounded integer results (including GPR destinations). Assembly fixtures compare against Unicorn: **1132/1132**; existing FP **20/20** and integer/memory **19/19**. These verify result bits under default FPCR, not complete FPCR/FPSR behavior. Native fixture-only host identity/probe storage repairs missing test link dependencies. Three-module relift/build succeeds (136/136 parts, revision `432362f493b79c72`); full-vector differential recheck and browser validation follow. Content-addressed revision caches keep every previous generated directory and prevent stale generator output reuse without destructive cache deletion.

**Dynamic verification:** Full 128-bit SIMD results still pass 1132/1132. The new wasm passes **17 browser tests (8.1 s)**. Default-path 150 s with explicit nonzero tracked-target assertions passes: 1771 draws, 3542 support bindings, 1771 guest uniforms, zero unreflected/upload/GPU failures and `initHistory.bad=[]`. Tracked seq494/495 now initialize at 1920x1080 / 854x480, then seq513/514 at 1280x720 / 854x480. These varying loading/UI targets must not be equated with the two swapchain textures; present identity remains a separate question. Stage remains 4 / task 3 and the screenshot is not a title. Evidence: `/tmp/nxweb-20261129-c3-default-scalar.{log,json,png}` and `/tmp/nxweb-20261129-scalar-gates.log`.

**Not completed:** Title and A17 completion; C GetStorageSize/Alignment still disagree with the JS block-linear/mip/format footprint. Bounded same-storage read/attachment diagnostics now include shader reference counts, without changing draws or resources. The previous GPU-only `-support600` run fails at 297.6 s / stage 7, task 2: 5706 draws, 11412 support bindings, 6285 guest uniforms, zero unreflected/upload/pipeline failures, two GPU errors for one 32³ R8 texture read/written within a render pass. Cube errors are absent in that coverage; no 600 s stability claim. BC4 attachment skips remain open.
**Next goal:** Finish the isolated full build, run browser gates, then compare actual window sizes/storage/pixels before investigating the next resource-usage conflict.
**Evidence:** `/tmp/nxweb-20261129-c3-default-dims.{log,json,png}`, `/tmp/nxweb-20261129-{fp-convert,fp-existing,arith-existing,scalar-build}.log`, `/tmp/nxweb-20261129-c3-exp23-support600.{log,json,png}`.

---

## C3 — Actual sampler bindings and immutable attachment views

**Date:** 2026-11-29
**Goal:** Resolve the real-game 3D-resource/2D-shader mismatch and retain NVN attachment view selection through command recording.

**Completed:**
- Implement the copyable 16-byte NVN view setters/getters/Compare; correct pool-view field offsets against the pinned reference `view_t`. Record the actual a3/a5 render-target views in existing 24-word snapshots without changing the draw-packet ABI.
- Preserve texture handle/cbuf/type reflection, decode the c2 combined/separate table slot from the packed handle instead of ranking resource bindings, and upgrade 7628/10047 local cache entries. Keep legacy mapping for manifests without decoded slots. Capture at most eight complete mismatched bindings with program, shader keys and all NVN texture descriptors.
- Cache sampled views per binding's target/mip/layer/swizzle while sharing the original GPUTexture. Preserve render-target mip count and use selected mip dimensions for viewport/scissor defaults.
- Default three-module incremental build succeeds. Native copied-view snapshots pass under ASan/UBSan (1 test); shader reflection passes 3 tests. Official six gates plus GPU regressions pass **14/14 (8.4 s)**, including sparse texture slot 5 versus decoy slot 0 and red/green readback from different faces/mips of one cube storage.

**Real-game evidence:** The first 300 s exp23 run (`-slots`) passes strict checks: **4782 draws / 4782 bound uniforms, zero unbound/upload failures/GPU errors, no replay failure reasons or pipeline errors**. It reaches sampled stage 0→4→5 / task 3; this does not cover the later MRT/title path or prove the old mismatch absent there. The next 600 s-cap run (`-views600`) fails after 5.2 minutes at stage 7 / task 2: 6516 draws, 7890 bound uniforms, 301 GPU errors and no upload/pipeline failures. Full binding evidence identifies a 64² six-face RG11B10 cube in real slot 0, while the fragment instruction declares cube-array (reflection type 261, handle 8, cbuf -1). Its `tex_queried` is empty: this mismatch does not originate from a missing offline QuerySamplerType answer. A second error reads the same cube as 2D. This is an early failure, not a completed 600 s stability run.

**Follow-up:** The pinned native reference `nvn_mtl.m::tex_fit` confirms Maxwell instructions carry their sampling dimension independently of descriptor shape. Create compatible 2D-family views of the same storage (one cube-array element, or first selected 2D layer), preserving actual mip/layer/swizzle. Do not bridge 3D/2D, replace storage or alter shader declarations. The browser gates and existing GPU regressions pass 14 tests; after supplying the new fixture's required getModule callback, its dual-instruction regression passes separately without further runtime changes (15 tests total). Actual pixels are `[255,0,0,255,0,255,0,255]`; a 3D input remains 3D when 2D is requested. The 600 s-cap `-fit600` real-game rerun is in progress. View/slot checkpoint committed as `e37cde2`; existing diagnostic work remains outside the commit.

**Second strict rerun:** `-fit600` fails after 5.0 minutes at stage 7 / task 2 (6894 draws, 8653 bound uniforms, two compatible views, 39 GPU errors). The cube-array cause is absent; remaining cube→2D validation comes from fallback canvas blit, outside guest bindGroup diagnostics. Select the recorded attachment face/mip for that blit. Also retain 63 renderTarget skips (`fmt49`, BC4) as an open descriptor/packet question.

**Support-data follow-up:** A corpus scan finds 203 WGSL shaders reading support fields; some divide coordinates by render_scale, previously zero in unreflected placeholders. Recognize the exact generated eight-field schema and initialize 73 unit scales at WGSL offset 84 / stride 4, independently of guest banks. The native MSL layout's offset 192 / stride 16 does not apply. Unknown schemas remain unreflected. VS/PS first/middle/last scale readback yields `[64,128,255,255]`; two focused GPU tests pass (1.3 s). The bounded zero-dimension HLE trace builds successfully. Six official gates and existing/new regressions pass 16 tests; the fallback-present fixture passes separately after supplying its required module heap (no further runtime changes), for 17 tests total. Actual recorded cube face/mip→fallback canvas pixels are `[64,128,255,255]`, one storage and one blit, with no GPU/replay errors. A default-path 150 s run (`-dims`) is in progress before returning to longer exp23 coverage.

**Not completed:** Title/Great Plateau/default-path acceptance, A17 completion writer, format reinterpretation and depth/stencil sampling aspect. exp23 changes loader progression and remains diagnostic evidence.
**Next goal:** Inspect the longer run's actual GPU/state coverage and continue from its first concrete blocker.
**Evidence:** `/tmp/nxweb-20261129-views-complete-build.log`, `/tmp/nxweb-20261129-view-gates.log`, `/tmp/nxweb-20261129-c3-exp23-slots.{log,json,png}`; `tests/runtime/test_nvn_view.py`, `tests/shader/test_cbuf_reflection.py`, `tests/browser/{texture-slots,texture-view-selection,cube-views}.spec.mjs`.

---

## C3 / A17 — Reflected uniform slots and a reproducible baseline

**Date:** 2026-11-28
**Goal:** Correct Maxwell constant-buffer slot to NVN uniform-index mapping, validate actual browser uploads, and collect A17 exclusive-store completion evidence without changing guest state semantics.

**Planned validation:** Default three-module incremental build; official r0/r1/r2/gpu/r3/r4 gates; focused uniform-binding regression; one bounded exp23 browser run with logs and screenshot under `/tmp/nxweb-20261128-*`.

**Completed:**
- [x] Default three-module incremental build and all six official gates (6 passed, 6.0 s).
- [x] Local reference `totk_xlate/Service.cs::Reflect` confirms Maxwell banks 3..16 map to NVN uniform indices 0..13. Preserve banks as `resources[].cbuf_slot` through binding renumbering; migrate resumed caches and provide `--refresh-reflection` without requiring the inventory/translator. Upgraded 9744 of 10047 local entries.
- [x] Replay selects uniforms by stage and reflected bank, never by SPIR-V binding. Reserved/unreflected/unbound slots and failed uploads remain counted; at most 32 diagnostic notes. Expose counters in worker snapshots; no C/JS packet ABI change.
- [x] Two Python regressions pass. Two Chrome regressions pass, including real VS+PS GPU pixel readback `[51,153,255,255]` with sparse banks, deliberately misleading binding indices, per-stage decoys and shifted fragment bindings.
- [x] Pre-existing diagnostics and configuration deletion identified and preserved outside the milestone staging scope.

**Real-game progress:** Default 150 s passed its upload checks: 2536 reflected guest uniform bindings/draws, zero unbound user uniforms, upload failures or skipped draws. UI VS logs bank 3 / index 0 / guest `0xa066e000`. State remains 4 / task 3. Screenshot now has colored stripes (7.885% interior pixels above threshold 8, versus 0.00046% in the prior black screenshot), not a title screen. Initializer records seq494/495 still have zero dimensions and identical pool/offset; the export's 1280x720 fallback spans the later uniform/vertex buffers. This suggests a separate descriptor/storage issue, pending validation.

**Additional finding and fix:** The first exp23 run reached stage 11→12→0 and task 2→6, with 32247 recorded replay draws and 53995 reflected guest uniform bindings. The original diagnostic assertions passed, but the new uncaptured-error sink exposed **54440 GPU validation errors**: fragment stages without a color output still had a nonzero attachment write mask. The earlier claim that replay had zero GPU errors was not justified by JS exception counters. Fix each attachment's write mask from the fragment entry's returned `@location` fields, preserving depth-only and sparse-MRT draws; use asynchronous pipeline creation so invalid pipelines reject before caching. Chrome pixel readback verifies untouched blue attachments / sparse green output and deliberate invalid-format rejection (1 passed, 1.3 s). The six official gates and two uniform regressions also passed. Local corpus scan: 6265 fragment shaders, 19 without color outputs and 151 with sparse outputs; five existing WGSL files lack a fragment entry.

**Strict validation failure and follow-up:** The second exp23 run (`-pipeline`) correctly failed: asynchronous validation rejected the old default-layout placeholder pipelines (missing vertex attributes), and the old readiness dependency then prevented all replay draws. GPU capture also exposed 3D CPU writes allocated as 2D and default per-stage texture limits (10 errors total). Register only compiled VS/PS keys; validate actual pipelines from draw packets. Parse nested parameter annotations correctly, allow vertex-index-only draws, preserve CPU-written texture dimensions/layers/depth, and request supported texture/sampler limits. The extended Chrome suite passes **10/10 (6.1 s)**, including a 3D depth-slice readback and the full stage-pair→draw-pipeline→uniform→pixel path. Vertex parsing finds 19109 attributes across 3664 of 3733 cached vertex shaders.

**Third-run result:** Actual replay recovered (8782 draws / 9391 reflected bindings), but strict validation still failed: 3822 uncaptured GPU errors and 25108 pipeline-error skips, dominated by missing RG11B10 renderability/component-swizzle feature enablement and a missing depthSlice on 3D attachments. Centralize supported device-feature/limit requests and supply the selected 3D slice. RG11B10 render→bgra swizzle→RGBA8 readback yields `[64,128,255,255]`; 3D write→slice clear→readback also passes. All six official gates and five new Chrome regressions pass **11/11 (6.3 s)** (`/tmp/nxweb-20261128-feature-gates.log`).

**Fourth-run result:** Replay reached 32103 draws / 53457 reflected bindings and stage 12→0, task 6, but strict validation failed again: BC4 uploads had an illegal render-attachment usage (21916 GPU errors and 457 pipeline-error skips across the wider draw coverage). Compressed/RGB9E5 texture uploads and CPU writes now retain sampling/copy usage without unsupported attachment usage; BC4 upload validation and all other Chrome regressions pass **11/11 (6.2 s)**. GPU snapshots preserve the total error count plus bounded non-cascade causes; actual pipeline failures now have a separate bounded message list.

**Later strict runs and verified fixes:** The fifth run (`-bc`) failed early (6422 draws, 1198 GPU errors, 25 pipeline-error skips), exposing multi-mip attachment views, compressed 1x1/2x2 mip copy extents, MRT byte limits and cube views. Use independent single-mip/layer attachment views, block-aligned physical BC copy extents and the advertised MRT byte budget. The sixth run (`-views`) eliminated those first errors but still failed (6260 draws, 1038 GPU errors, no pipeline errors): cube resources were allocated as one-layer 2D textures, MRT attachments aliased the same subresource and short placeholder uniforms violated the translated 64KiB binding size. Allocate cube/cube-array render targets from their native target/depth, retain their sampling views and use separate face attachments. Pad GPU uniform allocation to 64KiB while copying only the original guest range; reserved/unreflected contents remain explicitly counted and unresolved. All six official gates and six new Chrome regressions pass **12/12 (6.1 s)**, including shared cube/cube-array face write→sample pixel readback and 16-byte guest bindings against 64KiB shader declarations. r4 now waits for its existing NVN/thread/map milestones together, fixing an observed log-delivery race without increasing its timeout.

**Final real-game boundary:** The seventh current-source run (`-cube`) **failed its strict assertion**: 5159 replay draws, 5190 reflected bindings, zero unbound user uniforms/upload failures/pipeline errors, but one root GPU error plus two cascade errors. A 32³ R8 3D resource was bound to fragment binding 1 declared as 2D. Stop-on-error ended the run at sampled stage 5 / task 3; the screenshot remains black. Counts from these different stopping points do not prove a general error reduction. No title-screen or G3 acceptance is claimed. Preserved artifacts: `/tmp/nxweb-20261128-c3-exp23-cube.{log,json,png}`, `/tmp/nxweb-20261128-scene-cube.log`.

**Not completed:** Zero-error real-game replay, title-screen visibility and A17 writer/stability. Reserved/unreflected driver constant data remains unresolved despite correct GPU allocation size. Earlier default-run results predate GPU-error capture. Verification uses the preserved original diagnostic worktree; those C/probe/configuration changes are not part of this milestone commit.
**Next goal:** First reconcile the sampled-resource dimension mismatch: trace the program/key, all NVN texture stage/index/handles/descriptors and reflection texture handles/cbuf slots; compare the current ordinal mapping and offline texture-query answers (`ANSWERS.tex` is empty). Slot mapping, view selection and translation-query type are hypotheses, not established causes. Also capture the currently ignored `SetRenderTargets` a3/a5 view arguments in texture snapshots to distinguish actual MRT face/mip subresources. Then trace missing builder dimensions/footprints. For A17, investigate the ordinary-store watch cache and actual completion store rather than inferring CAS behavior from absent logs.
**Evidence:** `/tmp/nxweb-20261128-build.log`, `/tmp/nxweb-20261128-gates-baseline.log`, `/tmp/nxweb-20261128-uniforms.log`; `python3 -m unittest discover -s tests/shader -v`; `tests/browser/uniforms.spec.mjs`. This entry tracks only the current session's changes.
**Milestone:** `ac98d7e` — reflected uniform binding, cache migration and synthetic regressions.
**Validated API checkpoint:** `tests/browser/{cube-views,gpu-features,fragment-outputs,texture-writes,uniforms}.spec.mjs` plus the six official gates: **12 passed (6.1 s)**, `/tmp/nxweb-20261128-milestone-gates.log`. Python reflection regressions: 2 passed. The second milestone commit carries this source/test/documentation checkpoint and retains the real-game failure as an open blocker.

---

## A17 — 场景门地址纠错与受控重提交复验

**Date:** 2026-11-28
**Goal:** 复核受控 `3→1` 回写的 300 s 成功路径，并让 scene-switch gate 的静态地址与运行时探针一致。

**Completed:**
- [x] 默认三模块 build exit=0；本轮 watcher 源码 mtime 10:29:53–10:29:59，`botw_main.wasm` mtime 10:37:17，日志 `/tmp/d6-build-gatewatcher-retry.log`。
- [x] 官方 r3+r4：2 passed (4.6s)，日志 `/tmp/d6-gate-r3r4.log`，对应上述 build。
- [x] 静态确认 `0x1e10470` 与 `0x1e0b160` 读的是 runtime VA `0x3c9fd98`（`0x3c9f000+0xd98`），不是字符串槽 `0x3c9ed98`；此前错误地址推断已在计划中作废。
- [x] 增补并编译 `[g98w]` 重叠 store watcher、`[d8w]` 缓存后的动态任务状态 watcher，以及 bulk overlap `[g98b]/[d8b]`；`git diff --check` 通过。
- [x] gate watcher 定向验证：`tests/browser/zz_a17_gate.spec.mjs`，`1 passed (5.1m)`，日志 `/tmp/a17-gate-watcher-300-d6.log`。

**Not completed:**
- [ ] gate byte 运行时证据：唯一 `[g98w]` 命中是 `0x3c9fd98 old=0 new=0 pc=0x1e483e0 lr=0x1e48324 st=3 tid=1`（日志行 22810），`[wd] g98=0`；该同值写不是 gate 解除证据，`0x1e10470` handler 入口本轮仍 0 命中。
- [~] d40 任务状态普通 store watcher `[d8w]/[d8b]` 无命中。成功轮 `[d8]` 记录过 `d8+0x40` 的普通写 1（`pc=0x1e0af34`）与 2（`pc=0x2c4cd34`），但没捕获 2→6。静态发现 `nx_excl_store` 对齐 4/8-byte 路径直接执行原子 CAS，绕开普通 store hook；这是待验证的漏检原因。已追加 `[d8x]` 到 `nx_ops.h`，按物理地址筛选运行期 `nx_w_d8+0x40`、size=4、st>=7，记录 cmp/desired/post/ok/VA/phys/pc/lr/tid；源码尚未重新构建/运行，实际 writer 未定。
- [ ] **时序波动已复现**：此前 300 s、600 s、重复 300 s、replay-off 300 s 均停在 stage 11；这轮同构建带 gate watcher 的 300 s 却进入 stage 12 并于约 1410M steps 到 stage 0。不能再把前三次未完成认作确定的语义回归或“只是慢”，A17 单一根因保持待验证。

- [ ] 截图 `/tmp/nxweb-exp23-300-20261128.png` 仍全黑。重放统计：frames=7625、draws=37716、presents=20542、clears=17000、textureSkips=0；skipped=289（287 noProgram、2 pipelineBudget）。未匹配到 unlifted/fault/ABORT/WebGPU fatal 错误。
- [ ] **修正 C3 旧结论**：此前“present 路径已验证正确”过强。现有 `[drawd]` 证据显示 UI quad 从 `0xa064c000` 采样，同时渲染目标为 `0x111cd000`；这更像离屏源与窗口目标，不足以证明 `0xa064c000` 是实际窗口交换链目标。present 的身份映射需重新验证。

**Next goal:** A17：默认三模块 build 验证新增 `[d8x]` 能编译，再跑 r3/r4 与 exp23 300 s，确认完成态是否来自 exclusive CAS；之后比较成功/失败轮 worker/task 进度。C3：实现有证据支持的 Maxwell cbuf slot→NVN UBO index 映射（UI VS slot 3 → NVN index 0），验证 uniform 是否进入 shader，再重验离屏纹理到实际窗口目标提交链。保持运行时语义不变，先收证据再修。

**Evidence:** 官方门禁 `/tmp/d6-gate-r3r4.log`；gate watcher 成功轮 `/tmp/a17-gate-watcher-300-d6.log`（`d40 2→6` 行 197328、stage 12 `[wd]` 行 199069、`g98w` 同值写行 22810）；C3 `[drawd]` 行 15019；UI shader manifest 与 reflection：`build/shader-cache/manifest.json`、`build/shader-cache/e4b5b0967a3cd0b34a651ab97dd905f69265b56fc2adfbe154fcfb65b4287e76.res.json`。本轮未提交。

---

## C3 — 呈现纹理捕获（窗口交换链）

**Date:** 2026-11-27
**Goal:** 判断黑屏是否因为 replay blit 的目标与 guest 实际 present 的纹理不一致。

**Completed:**
- [x] `nvnWindowPresentTexture`/`nvnQueuePresentTexture` 解析窗口交换链纹理（`O_WINDOW` textures → `O_TEXTURE` storage/尺寸），导出 `nx_nvn_present_storage_{lo,hi}/w/h`；replay 按 storage 优先 blit 该纹理。
- [x] 实测：两个交换链槽（`0x111cf020/0x111cf100`）都指向 storage `0x111cc0c0`、尺寸 0×0；replay 的 store 无此 storage（`[pres] no replayed texture ...`）⇒ present 的纹理不是 replay 渲染过的目标。
- [x] 身份对比（`[texreg]` + `[pres]`）：注册表 id 512/513 = `0xa064c000` 1280×720 fmt 0x3d（replay 已上传）；窗口 builder 纹理对象按 `pool->a + t->b` = `0x111cd000/0x111ce000`（store 中无）。两者不是同一身份。
- [x] 尝试窗口池回退：按对象指针查注册表失败，改用“唯一 1280×720 fmt 0x3d 注册项 = 交换链 `0xa064c000`”。600 s 轮停在 stage 11（无 present），效果**未验证**。
- [x] 复跑 stage 12→0、`d40 2→6`、draws 131935、textureSkips=0、0 pipeline/bind/frame/upload 错误。

**Not completed:**
- [ ] 标题场景仍未可见。**修正（2026-11-28）**：此前将 `0xa064c000` 断定为实际交换链目标、并将纯黑归因于 guest 未绘制标题内容，证据不足。后续 `[drawd]` 表明 UI draw 从 `0xa064c000` 采样、render target 是 `0x111cd000`；需先闭合离屏源→实际窗口目标的提交/呈现身份链，并验证 uniform cbuf mapping。
- [ ] `st=0` 处理器 `0x1e07bf0` 等待 `[scene+0x2a8]`；装载后该字段为 0（序列对象移到 `+0x2a0`），下一序列对象的生产者未定位。
- [ ] stage 11 装载完成时序波动（有的轮 600 s 仍 `d40=2`）。
- [ ] `non-black` 仍 0.0%（现采样目标为 rgb10a2 交换链，探针不再输出）。

**Next goal:** 找为标题序列写 `[scene+0x2a8]` 的生产者（`0x1e205dc`、BootUp 场景管理器、applet 会话），确认标题序列为何未启动。

**Evidence:** `/tmp/c3pres900.log`（`[pres] storage=0xa064c000`、无 miss、stage 12→0、`d40 2→6`、327291 draws、0 错误）、`/tmp/nxweb-pres900.png`（全黑像素）、`/tmp/c3stall0.log`（`[stall0]` 线程/同步环）、`/tmp/c3jto.log`（`[jto]` 分发表，st=0→`0x1e07bf0`）。

---

## C3 — 混合状态捕获与回放

**Date:** 2026-11-27
**Goal:** 让重放复现 guest 的 alpha 混合，判断黑色淡入/覆盖层是否为标题黑屏原因。

**Completed:**
- [x] 定位绑定 API：`nvnCommandBufferBindColorState`/`BindBlendState`（此前 `classify()` 的 `Bind` 将其当 no-op）；颜色字 `0x83ff`（8 目标 blendEnable），blend 字 `0x4860a1828`（SRC_ALPHA / ONE_MINUS_SRC_ALPHA / ADD，枚举来自参考 `nvn_mtl.m`）。
- [x] 实现：C 侧 per-CB 捕获 + draw packet 新字段（偏移导出）；worker 解析；replay `blendFor()` 逐目标映射 WebGPU blend 并纳入 pipeline 签名。
- [x] 验证：门禁 2 passed；600 s 轮 stage 12→0、draws 160254、textureSkips=0，0 pipeline/bind/compile 错误。

**Not completed:**
- [ ] `non-black` 仍 0.0%。下一假设：呈现目标选错——replay 只 blit/探测最后一个渲染目标组；应改为 blit guest 实际 present 的交换链纹理（id 512/513）。
- [ ] UI 四边形首个 UB 48 B 全零（`[drawd]`），需确认其为黑色覆盖层还是无效槽。

**Next goal:** 跟踪 present 的交换链纹理并改为 blit 该目标；复核标题像素。

**Evidence:** `/tmp/c3mix600.log`（stage 12、d40 2→6、0.0%、0 错误）、`/tmp/c3blend2.log`（`[bl]` 状态字）、`/tmp/nxweb-mix600.png`。

---

## C2/C3 — shader ring 顺序、pipeline 兜底与剩余变体

**Date:** 2026-11-27
**Goal:** 消除 `noProgram` 的剩余来源，验证 13 个新变体。

**Completed:**
- [x] `scanShaderRing` 按发布序（seq）处理 ring 槽，修复“同轮内 high 提前推进导致低 seq 槽被永久跳过”（槽位序 ≠ 发布序）。
- [x] pipeline 兜底扫描（每 2 s，含在途去重），针对 `stages=[vs=…(ok),ps=…(ok)] base=none`。
- [x] 13 个新 vs/ps 变体经扩窗 + 最小长度探测翻译进 manifest（10034→10047）。
- [x] 两个剩余 `noProgram` program 的 vs key 被 Tint 拒绝（非一致控制流采样）；按 `tools/shader/fix_wgsl.py` 规则改写后 `compile failed=0`、`npdiag: no program is missing a pipeline`。
- [x] 门禁 `r3+r4` 2 passed；360 s 轮 stage 12→0 可到达、`textureSkips=0`、draws 64695。

**Not completed:**
- [ ] 最新 `noc` program 的两个 key 在 manifest 中但从未编译；miss 日志/dump 仅 cs —— 疑似 graphics miss 的 dump 因地址/长度边界失败而未入队/未落盘。
- [ ] 6 个 cs 零 code（`[sk] unresolved data=0x1b200`）；O_BUFFER 回退实测无效已回退。
- [ ] 标题仍黑（`non-black 0.0%`）：420 s 轮（负载 12–26）已到 stage 12、`d40 2→6`、`compile failed=0`、`textureSkips=0`，剩余 `noProgram` 为瞬态；下一步查未绑定纹理槽与 depth-array 比较采样绑定。

**Next goal:** 未绑定纹理槽（`stage1 old=3/4`）与 `texture_depth_2d_array` 比较采样的真实绑定；必要时加 canvas 像素探针区分“未呈现”与“内容黑”。

**Evidence:** `/tmp/c3sweep.log`、`/tmp/c3wgf3.log`（compile failed=0、npdiag 干净）、`/tmp/c3final.log`（420 s、stage 12、d40 2→6、0.0%）、`/tmp/shdump5.json`、`/tmp/ext-winners.json`、`/tmp/ext-inv`。

---

## C3 — 深度纹理采样与完整变体实验

**Date:** 2026-11-27
**Goal:** 消除重放侧深度纹理采样缺口，判断标题黑屏的下一层阻塞。

**Completed:**
- [x] `formatBinding` 支持采样深度纹理：0x32→r16float（unorm16→half）、0x34→r16float（f32→half）；深度附件路径不变。
- [x] 验证：`r3+r4` 2 passed；360 s `?exp=23` 到达 stage 12→0，`textureSkips` **8666→0**，`textures` 10，`draws` 61971，无 bind/pipeline/upload 错误。
- [x] 记录失败变体的完整变体翻译实验（17/40 可映射到 inventory 完整变体；高负载轮收益未证实）。

**Not completed:**
- [ ] 标题仍黑（`non-black 0.0%`）；`noProgram=216` 与未绑定纹理槽。
- [ ] 23 个无 inventory 前缀对应的失败变体。

**Next goal:** 解决 `noProgram` 与未绑定槽；安静环境下 stage 12 截图。

**Evidence:** `/tmp/c3depth.log`（textureSkips=0、stage 12、non-black 0.0%）、`/tmp/gate-depth.log`、`/tmp/c3depth2.log`（完整变体实验）。

---

## C3/C2 — 标题黑屏的下游缺口与缺失 shader 变体抓取

**Date:** 2026-11-26
**Goal:** 在 stage 12 帧线程解卡后，找出黑屏的直接原因并补齐缺失的 shader 变体。

**Completed:**
- [x] 重放统计：stage 12 后每帧约 5.6 个 6 索引四边形；`texSkip` 1496–2481 全为深度格式（0x32/0x34）；`texUnbound` 1231–1682（样本 `stage1 ord2 old3`）；`noProgram` 311（manifest `misses=82`）。
- [x] 运行时抓取：worker 在 manifest miss 时读 shader ring 的 `control`/`code`，页面 `window.__nxShaderDump` → `/tmp/shdump.json`（82 条）。
- [x] 离线翻译：临时 inventory → `tools/shader/translate_wgsl.py` → `build/shader-cache`（manifest 9975→10017）；42/82 成功，40 失败（`totk_xlate` 抛 `ArgumentOutOfRangeException`）。
- [x] 复跑：已到阶段的 manifest `misses` 82→0，无 `noProgram` 跳过；黑屏未变（`non-black 0.0%`）。

**Not completed:**
- [ ] 40 个失败变体的翻译（translator 异常）。
- [ ] 深度纹理（0x32/0x34）采样支持与未绑定纹理槽（stage1 old3/4）。
- [ ] 安静环境下跑到 stage 12 的标题像素验证（本轮高负载只到 stage 11）。

**Next goal:** 修 40 个失败变体 + 深度纹理采样；再跑 stage 12 截图。

**Evidence:** `/tmp/c3replay2.log`（fmtSkip/texUnbound/reasons）、`/tmp/shdump.json`（82 条）、`/tmp/c2dump.log`（misses=0、stage 11、non-black 0.0%）、`/tmp/nxweb-c2-after.png`（黑屏）。

---

## C3 — stage 12 帧线程空页锁活锁（已修复）

**Date:** 2026-11-26
**Goal:** 解释并消除 stage 12 起引擎帧线程停止提交 NVN 的直接原因。

**Completed:**
- [x] 定位：t4/tid=1 卡在 `0x24f9240` 的排他存储释放循环（`0x24f9330..0x24f9334`），`x21=0`、锁字 `0x160`、`lock=0x80000000`、`excl_val=0`。
- [x] 根因：dispatcher **cmd 0xc** 的 `x2=[x20+0x28]` 在 stage 12 短暂为 0；锁地址落到空页 `0x160`；acquire 排他写把 `0x80000000` 写入空页，空页读返回 0 → 释放 CAS 永不匹配（运行时“空页读 0/写丢弃”与排他存储路径不一致）。
- [x] 修复：`nx_excl_store` 对 `VA < NX_NULL_PAGE` 同样按写丢弃执行并返回成功；前 24 条 `[nx0]` 记录，`[wd] nx0=` 计数。
- [x] 验证：`r3+r4` 连续 3 次 2 passed；240 s `?limit=240000&exp=23`（清理探针后的构建）：stage 12→0（下一序列），`draws` 25240→45673+，`nx0` 0→670，无 `[stall12]`/fault。另一次门禁 r4 单独失败（等待点已过、`[gt] pthread_create` 尚未进入捕获日志）——随后 3/3 通过，判定为测试等待/日志捕获竞态，非行为回归；未改超时。

**Not completed:**
- [ ] 空子对象 `s40=[x20+0x28]=0` 的置位者/时序仍未定位（C3 待查，不得静默忽略）。
- [ ] 标题仍黑：重放 `non-black 0.0% max 0`；新缺口 `unsupported texture format 0x32`、`no texture bound for texture_2d<f32> stage=1 ord=2`。

**Next goal:** 补齐重放侧纹理格式 `0x32` 解码与 `texture_2d` 绑定缺口，再判定标题画面。

**Evidence:** `/tmp/gate-r3r4-clean.log`、`/tmp/c3nullfix.log`（探针轮：stage 12→13→0、draws 47274+）、`/tmp/c3clean.log`（清理后构建：stage 12→0、draws 45673+、nx0 670）。

---

## A17 — 状态回写先行 / 重提交放行（受控修复）

**Date:** 2026-11-26
**Goal:** 以 `?exp=23` 成功路径为基准，把“装载任务状态 3→1 的写回”实现为按任务限定、带计数与日志的受控修复，并验证 `d40=6`、stage 12。

**Completed:**
- [x] `runtime/src/overrides.c` `0x2c4c930` 入口：当 `x0 == [scene+0x8d0]` 且 `[x0+0x40] == 3` 时，先把状态写回 1（运行中→就绪），再让原有 `{0,1,6}` 闸门放行重提交；取代 `?exp=23` 的诊断写。
- [x] 计数/日志：`[swb] load task ... status 3 -> 1, re-submission released ... n=<count>`；`[wd] ... d40=.. swb=..`。
- [x] 门禁 `r3+r4` 通过（2 passed，无 unlifted/ABORT）。
- [x] 300 s（`?limit=300000&exp=23`）达到 `st=12 d40=6 swb=1` 并稳定；`[d40x]` 3→2→6。
- [x] 默认启动 150 s 对照：`st=4 d40=3 swb=0`，修复不改变默认行为、无 fault。

**Not completed:**
- [ ] 标题画面仍为纯黑（C3）——与 stage 12 冻结/场景内容产生同源，需另开里程碑。
- [ ] `0x2c4c8a0` 同步委托返回链的根因（写回为何丢失）未定位；本修复为受控 workaround。

**Next goal:** 回到 `0x2c4c8a0` 委托链，定位“完成写回丢失”的根因并移除 workaround。

**Evidence:** `/tmp/gate-r3r4-a17fix2.log`；`/tmp/a17fix300.log`（`[swb]` 行 169227、`[d40x]` 行 169303/194557、`[wd]` 末段 st=12 d40=6 swb=1）；`/tmp/a17default150.log`。

---

## A17 — 装载 Job 的未入队状态（进行中）

**Date:** 2026-11-26
**Goal:** 让标题场景装载完成（`d40 3→6`），从而进入 stage 12 并出画面。

**Completed:**
- [x] 资金链收口：装载 Job `d8+0x28` 在 st=0 被 worker Execute 一次（`0x226db10`），st=3 主线程调用
  `TryStart`（`0x226dbb0`）时 `c8=0x7fffffff`、`d4=1`，不满足 {3,4,5} → 被拒，此后无 Execute。
- [x] 请求提交点确认：`0x2c72738..0x2c72754` 在 st=0 已调用 `0x2c81820` 提交，随后 `r+8 |= 8`。
  （此前“请求从未提交”的结论作废。）
- [x] `d800` 的 `vt[+0x30]`=`0x2c4c8a0` 语义：同步执行完成委托并把结果位写 `task+0xa`；该调用不返回，
  故消费线程写不回 `status 5/6`，`d40` 恒 3。
- [x] 消费线程 = 常驻几何 worker（tid 复核：`arg=0xb3ee5020`、`wait=0`、PC 在 `0x29ea970..`）。
- [x] 处理器对象更正为 `[0x3cca2d8]=0x97821940`（`vt=0x3be2090`），请求对象 `r=0x97821aa0` 内嵌于 `+0x160`。
- [x] 探针方法学：禁用硬编码 guest 地址；宿主 memset/memcpy 快路径绕过存储钩子（已加区间重叠检测）。

**Not completed:**
- [ ] 找到把 Job `d4` 置为 3 的入队调用（`[d4w]`/`[bw]` 均 0 命中，因状态在 Job 被链接前写入）。
- [ ] `d40 → 6`、stage 12、标题画面可见。

**Next goal:** 在 `0x2c81820` 捕获其创建/使用的 Job 地址，自创建时刻起监视 `+0xd4`，取得状态写入序列。

**Evidence:** `docs/EXECUTION-PLAN.md` 的「A17 现状总结」；日志 `/tmp/{jl3,jl2,d4w2,bw,scan4,w168b}-run.log`；
提交 `035f0bd`（文档压缩）与分支 `wip/a17-diagnostics` 上的探针提交。

---


## R4 — TLS slots, NVN feature level, slot arena, resource archives

**Date:** 2026-11-21
**Goal:** unblock `nnMain`'s resource/interface initialisation after the all-threads milestone.

**Completed:**
- [x] **Root-caused the map probe livelock**: the resource map's capacity comes from the
  slot arena at `[0x3cbf6e0]` (`+0x10c` next slot, `+0x110` total). On our boot the arena
  was never created, so capacity stayed 0 and the probe loop ran ~2^32 iterations.
- [x] **TLS slot HLE** (`overrides.c`): the SDK's `AllocateTlsSlot`/`GetTlsValue`/`SetTlsValue`
  dereference a per-thread manager at `[[tpidrro_el0]+0x1f8]`, which the Horizon loader/kernel
  supplies. Our boot/guest threads start with a bare TLS page, so every slot read 0. The three
  APIs are now host-side, keyed by the thread's TLS base. nnMain's per-thread memory resource
  (`slot 4 = 0xc000310`, later per-thread heaps) now survives.
- [x] **NVN `nvnDeviceGetInteger` ABI fixed** (`nvn_hle.c`): BOTW calls it as
  `(device, pname, int *out)` and checks `pname 0 == 0x35`, `pname 1 >= 0x137` right after
  `nvnDeviceInitialize`. We were writing to the pname argument instead of the out pointer.
  With the correct reply, graphics init proceeds and creates the slot arena
  (`arena=0x11005040`, `total=0x812c`).
- [x] Resource map now allocates its bucket table (cap ≈ 0x4000) and the probe livelock is gone.
- [x] r4 now asserts the device-integer replies, and only tolerates a data-driven fault at the
  documented resource-archive address (any other unlifted target still fails the gate).
- [x] **RomFS index was unreadable**: the binary writer emitted a 28-byte header but recorded
  `entries_off = 24`, shifting every entry by four bytes, so *every* lookup missed. Fixed the
  builder; RegionLangMask, ResourceSizeTable, fonts and all Bootup/Title packs now open.
- [x] **Mount names**: the game mounts RomFS as `content` (`MountRom("content", …)`); the fs HLE
  only accepted `rom:`. `MountRom` names are now recorded and matched.
- [x] **Platform-token alias**: the dump names the Agl archive `Nngfx_NX_NVN` while the game asks
  for `Nin_NX_NVN`; a RomFS alias matches directory + base + suffix across the token.
- [x] **Local pack overlay** (`tools/extract_pack_overlay.py`): BOTW keeps GSys/KSys/Agl archives
  inside `Pack/Bootup_Graphics.pack` (standard SARC). The three members (2.8 MB) are served exactly
  as stored — they are Yaz0 streams and the game decompresses `.ssarc` itself — extracted into
  `build/botw-fs/overlay.bin`, indexed with bit 63 set and served synchronously from the preloaded
  overlay. The game now opens and header-reads all three archives.
- [x] Traced the resource interface factory (`0x282d1f0` → `0x2c81da0`): for each archive it
  returns 0. The loader state (`0x9ef4bf8`, stack) points at a buffer object (`0x97821c88`,
  vtable `0x3c0f970`) whose `+0x20` is 0; `0x2c6b8a0` bails on exactly that field, the state
  takes the failure path (`0x2c8915c`, status 9) and returns 0, and the caller stores null in
  the graphics singleton. `+0x20` is the result of the game's allocation wrapper
  `0x225cd50` (StandardAllocator vtable `0x3bb3cf8`); observed large requests include
  `0x3affee0`, `0x9ffee0`, `0x2e00000`, `0x17700000`, `0x2b600000`. Only the 16-byte file
  header is read, so this is not archive-format parsing.
- [x] Reattaching the detached wrapper implementation and invalidating the dead service-manager
  cache were both tested and do not change the factory result; the failure is inside the game's
  archive reader, not the stale cache.

**Not completed / blockers:**
- The resource interface factory fails before creating an interface: its loader virtual method
  `0x2c83320` returns `0x800017b8`, the state machine sets status 9 at `0x2c89078`, and
  `0x2c81da0` returns 0. `0x282d1f0` therefore returns 0, the caller stores null into the
  graphics singleton, and a later indirect call reads the poison word at guest address `0x30`
  (`0xbeef2929beef2929`) and faults at `0x2514e6c`.
- Reattaching the detached wrapper implementation, invalidating the dead `sm+0x9c06f0` cache,
  and serving the archives decompressed or as raw Yaz0 were all tested; the reader fails the
  same way, so the next step is to decode `0x800017b8` / the `0x2c83320` virtual reader contract
  (it reads only the 16-byte archive header and rejects the archive).

**Checkpoint (2026-11-21, current tree):** with the null-page semantics and the new
kernel-event plumbing, boot runs 40 s, 16 guest threads, no fault. The boot thread sleeps in
`svcSleepThread`; the game's main loop thread (`0x2cfd490`) runs and waits on a system event
(`[obj+0x98]`, handle 0x200) with a 100 ms timeout, so frames do not advance until that event is
signalled. The old `0x2514e6c` poison fault is gone. Next: vsync/frame event signalling (B1).

**Next goal:** A8/A9 — identify the reader error `0x800017b8` (file/stream semantics or archive
header format expected by `0x2c83320`) and make interface creation return a heap object; then A7
(full resource registration).

**Evidence:** `npx playwright test tests/browser/r4.spec.mjs` (milestones: nnMain, NVN device
integers 0x35/0x137, arena), `[tls]`/`[cfg]` traces during bring-up, `build/wasm/botw_main.wasm`.

---

## R0 — Bootstrap & go/no-go

**Date:** 2026-11-19
**Goal:** repository scaffold; install emsdk/CMake/Ninja/Python deps/naga/Playwright;
prove (1) 3.5 GB wasm memory + pthreads + SIMD, (2) WebGPU rendering, (3) Playwright
self-test under COOP/COEP; commit `r0-bootstrap`.

**Completed:**
- [x] git init + scaffold
- [x] toolchain install (Emscripten 7.0.0 via emsdk; Python capstone/lz4/pyelftools; naga; Playwright/npm)
- [x] COOP/COEP + HTTP Range dev server
- [x] **spike A**: 3,250 MiB single allocation, 4 pthreads (sum 1,000,000), wasm SIMD, SharedArrayBuffer
- [x] **spike B**: WebGPU triangle, 21,504 lit pixels, vertex data authored in wasm (`source=wasm`)
- [x] **spike C**: Playwright Chromium e2e, screenshots, console/page error capture
- [x] VS Code tasks (bootstrap/build/serve/test/Simple Browser)
- [x] docs + upstream pins

**Not completed:** —
- CMake/Ninja not yet reinstalled from pip (R3 build uses emcc directly; install before CMake).
- Unicorn not installed yet (needed for broad differential fuzzing in R2).
- Simple Browser URI task is unverified (Playwright is the automated driver).

**Next goal:** finish R1 (loader model), R2 (lifter gates), R3 (wasm loader + first guest code).

**Evidence:** `npx playwright test` (3 specs pass), `docs/versions.lock`,
`build/spike/*`, commit `r0-bootstrap` tag.

---

## R1 — Data & loader model (mostly complete)

**Completed:**
- [x] `tools/import_botw.py`: verified ExeFS SHA-256 against `expected-v1.6.0.json`; linked 15.13 GB RomFS, ELF, fonts.
- [x] Module facts: main/sdk/subsdk0 images, 119,322 eh_frame functions (`docs/botw-1.6.0.md`).
- [x] RomFS index + blocking Range bridge in a worker; SHA-256 verified for 3 files (`r1.spec.mjs`).
- [x] `tools/lifter/loader_model.py`: 262,803 relocations modeled; only **22 unresolved** imports (glslc*, `nnosGetDefaultUserExceptionStackForApplication`, linker `__rel_dyn_*`).
- [x] `runtime/src/loader.c`: maps raw NSO images at 0x01000000/0x04000000/0x05000000, applies 262,781 relocations (7,953 cross-module), stubs 22 imports, finds entry `sdk+0x296c50` and `nnMain`.

**Not completed:**
- [ ] Runtime table fetch through the wasm VFS (native file I/O only).
- [ ] Loader integration test inside wasm.

**Next goal:** R2/R3.

**Evidence:** `./build/test_loader`, `build/loader-model.json`, `r1.spec.mjs`.

---

## R2 — Lifter core (substantial progress)

**Completed:**
- [x] AArch64→C emitter for integer/branch/load-store/call/ret/SVC/FP/SIMD/bitfield/exclusives/ccmp.
- [x] Differential gates: **19/19** integer/control-flow fixture, **20/20** scalar FP fixture.
- [x] Instruction coverage: **99.97%** of BOTW `main` (8,691,224 / 8,693,481; 2,257 rare SIMD/`.byte`).
- [x] 5,000 BOTW functions lift to 25 MB C and pass `clang -fsyntax-only`.
- [x] `fxm`/labels/tbz targets/dispatch table; `lift_nso.py`, `lift_elf.py`, `coverage.py`.

**Not completed:**
- [ ] Unicorn differential fuzzing (install `unicorn`).
- [ ] Atomics/exclusive correctness tests (current exclusives are plain loads/stores).
- [ ] Full-module lift + wasm compile (R3).
- [ ] Rare SIMD (`mvn`, `usra`, `cmeq`, multi-register `ld1/st1`, `fmaxp`).

**Next goal:** wasm build of lifted code; run guest fixtures in browser.

**Evidence:** `tests/differential/test_arith.py`, `test_fp.py`, `coverage.py` output.

---

## R4 — HIPC/CMIF services (in progress; 2026-11-20)

**Completed:**
- [x] HIPC/CMIF server ported (`runtime/src/ipc.c`): parse/respond, CMIF control, context requests, TIPC basics, move/copy handles, handle table.
- [x] `sm:` Initialize + GetServiceHandle; services `lm`, `apm`, `appletOE`, `aoc:u`, `pctl`, `set` (language/region queries).
- [x] Context-aware CMIF: requests carrying a 16-byte context (SFCI at `+0x30`) are parsed by scanning for the magic; responses mirror the context (SFCO at `+0x20`).
- [x] Guest threads (CreateThread/StartThread/Wait/Close) over Emscripten pthreads; per-thread guest TLS.
- [x] Atomic exclusive loads/stores (`LDXR/STXR`, 32/64-bit CAS) so guest spinlocks work with real threads.
- [x] Block-level AOT for large functions (one C function per basic block) to keep wasm locals under the engine limit; full build is 551 MB wasm / ~800k functions and **loads in Chrome**.
- [x] Boot sequence now: `nn::init::Start` → SVCs → sm Initialize → GetServiceHandle(lm/apm/aoc:u) → pctl/settings (bypassed by symbol HLE) → `SetHeapSize`.
- [x] Symbol-level HLE overrides (`runtime/src/overrides.c`): `nn::am::InitializeApplicationInterfaces`, `nn::oe::GetOperationMode/GetDesiredLanguage/GetPerformanceMode`, volume balance, `FinishStartupLogo`, pctl/settings readiness. These remove the applet-proxy ABI dependency for bring-up.
- [x] `SetHeapSize` enforces the application pool/image bound and returns `0x0A000000`; guest layout: modules `0x01000000..0x06000000`, stack `0x06000000..0x0A000000`, heap `0x0A000000..`, alias `0xF0000000`, arena 3400 MiB.
- [x] Fixed **pair base-overlap** in the lifter: `ldp/stp xN,...,[xN]` now captures the address in a temporary before writing the destination (this faulted in main startup on `ldp x8,x11,[x8,#0x18]`).
- [x] Added `clz/cls`; fixed CMIF context responses and SDK constructors at `loader_ready` (sdk/subsdk0 only).

**Findings:**
- `loader_ready` must **not** run module constructors: doing so faults in the first main init-array entry before the SDK is ready. The `module_inits` callback (later in `nn::init::Start`) is the correct place; it has not been reached yet.
- appletOE type-6 requests carry a 16-byte CMIF context (SFCI at `+0x30`); responses now mirror it. This fixed the previous `0x1a80a` parse error.

**Milestone (2026-11-20):**
- **`nnMain` reached** (`[boot] nnMain reached`, guest pc `0x1e53710`). The full chain now runs: `nn::init::Start` → SVCs → sm/lm/apm/aoc:u → pctl/settings (HLE) → `SetHeapSize(0xC3000000)` → nninitStartup → module constructors → nnMain.
- Fixes that got here: pair base-overlap (ldp/stp with base==destination), exclusive monitors with `wzr`/`xzr`, `clz/cls`, atomic exclusives, symbol HLE overrides, heap/pool layout.

**Current blocker:**
- **Allocator initialization is fixed/verified.** `nnMain`'s helper at guest
  `0x1e536d0` now succeeds end to end: `nn::os::SetMemoryHeapSize(0xC3000000)`
  → `nn::os::AllocateMemoryBlock(&p, 0x2000000)` returns `p = 0x0A000000` → the
  installer at `main 0x2d42180` stores `{buffer=0x0A000000, size=32 MiB}` at
  `main data 0x3d2fec8` (traced once: `[alloc] enter install x0=0xa000000
  x1=0x2000000`). `operator new` (`main 0x2d421e0`) works: a traced `new(0x548)`
  returned `0x97527e90`, and the resource map constructor at `main 0x225a550`
  published that pointer to `main data 0x3cbfc60` (traced: `[reg2] store
  x21=0x97527e90`). No host allocator surrogate is needed.
- Attempted a dedicated SDK-block arena (`AllocateMemoryBlock` → `0xCD500000`,
  outside the app pool) and a larger wasm arena; the former regressed into a
  `memset` overrun from another object whose length field was bogus, so the SDK
  path (block at `0x0A000000`) is kept for now — the installer works with it.
- **Null-vtable chain localised (2026-11-21):** the repeated null call is
  `main 0x2c81f58` (fn `0x2c81da0`); the interface it invokes comes from a
  caller-built descriptor (fn `0x2c7faa0` copies fields from it) whose embedded
  object's `+0x10` is zero. The manager singleton is healthy: factory
  `main 0x2256660` (via `0x2256500`/`0x2256ae0`) installs instance `0x32206690`
  through callback `main 0x2c733f0` into `main data 0x3d20df8`, and that instance
  has a valid vtable and `+0x10`. The failing object (`0x9751e960`) comes from a
  per-resource-type descriptor built by the resource-system initializer
  (`main 0x282d3a0` → `0x282d1f0`); its provider/interface member is never set.
  **Next:** follow `main 0x282d1f0`'s descriptor construction to the provider
  that should fill `+0x10`.
- **New blocker:** the map object `0x97527e90` is then looked up by
  `main 0x22817f0` (call chain `nnMain → … → 0x2289d7c`), but the probe loop
  spins because the object's control words are still zero: capacity
  `[obj+0x180] = 0` and bucket array `[obj+0x188] = 0` (watchdog trace).
  Constructor `main 0x225a550` takes its `x1 == 0` path and consults the global
  at `main data 0x2cbf018`; either that initialisation or the caller's `x22`
  argument is where to look next. The spin is not an allocation failure.
- applet/oe: HIPC/CMIF **domain sessions + applet v0 object service** are in
  place (see R4 finding); the boot does not reach `appletOE` yet, so the typed
  `IApplicationProxy` command tables are still pending.

**R4 progress (2026-11-20, third milestone):**
- [x] **Wasm tail calls**: every lifted tail dispatch is `musttail` (`return_call`);
  block-level AOT loops and guest call chains no longer consume wasm stack
  (`nx_dispatch(Ctx*)` with the target in `Ctx::nx_next`). This removed the
  "Maximum call stack size exceeded" wall at ~400 dispatches.
- [x] **Jump tables**: computed `br` case labels are discovered from the
  adrp/add/ldrsw pattern and lifted as block entries (12,991 in main, 4,841 in sdk,
  2,703 in subsdk0), so `nn::util::VFormatString` and friends no longer hit
  unlifted targets.
- [x] **NVN interface takeover**: `nvnBootstrapLoader` (sdk+0x442460) is host HLE;
  all ~90 NVN procs the game resolves get guest-callable entries in
  `0x0F000000+`. Builders/objects (memory pools, buffers, textures, windows,
  queues, sync/events, command buffers) keep host-side state keyed by the caller's
  opaque pointers; unimplemented procs log once with arguments.
- [x] **os/account**: system-event waits (vsync) are immediate; account is one
  fixed local user; `RngManager::GenerateRandomU64`, `AddressSpaceAllocator::AllocateSpace`
  and `CheckGuardSpace` are host implementations over the stack region.
- [x] **MapMemory ABI**: Horizon's `UnmapMemory` is `(dst, src, size)`; sizes are
  page-rounded; `src=0` maps anonymous alias stacks.
- [x] **12 guest threads** created and scheduled with alias stacks and TLVs; boot
  reaches `nvdrv`, all NVN procs, and the thread manager's steady state.
- [x] Browser harness boots asynchronously and reports progress; `r3` and `r4`
  Playwright specs pass (r4 asserts NVN/thread milestones and no unlifted targets).

**R4 finding (2026-11-20, fourth milestone):**
- [x] **Lifter: shifted immediates.** `add/sub/cmp/cmn` with `#imm, lsl #12`
  (large stack frames such as `sub sp, sp, #9, lsl #12`) dropped the shift and
  subtracted the raw immediate, leaving SP misaligned and corrupting stack
  pairs. Fixed in the emitter (LSL applied; other shifts now raise), which
  requires a full re-lift. This explains the vanishing registry pair (the
  `std::function` invoker read spliced bytes) and the misaligned-SP stalls.
- [x] Guest-thread initial SP is aligned down to 16 bytes like the Horizon
  kernel (the SDK's stack top is derived from a non-page-aligned stack size).
- [x] **sf/HIPC domain sessions ported** from the reference engine's hle_sf:
  session domain flag, `ConvertSessionToDomain` (object id 1),
  `DuplicateSession`, `QueryPointerBufferSize`, `CloneCurrentObject(Ex)`,
  domain-header parsing with object-close, and zeroed domain responses.
- [x] **Applet/oe application-proxy service v0**: `applet*` services get a stub
  handler that succeeds and returns a fresh domain object id for every command —
  the shape of the `IApplicationProxy`/`I*Getter` object-returning calls; value
  returns read 1 and buffers stay zeroed. Every (service, command) is logged once
  so the typed proxy model can be grown from real traffic. (The boot does not
  reach `appletOE` yet: the allocator/registry livelock comes first.)
- [ ] Null indirect calls are logged and treated as a void no-op during bring-up
  (the previous hard abort hid later progress); this should disappear after the
  re-lift.

**Not completed:**
- [ ] Condvar/mutex wake protocol correctness (current stall after 12 threads).
- [ ] NVN frame loop (acquire/submit/present) and WebGPU backend (R5/R6).
- [ ] Audio, input mapping, saves persistence (R8).

**Evidence:** `npx playwright test tests/browser/r3.spec.mjs tests/browser/r4.spec.mjs`
(2 passed, boot running at 40 s), build/lift/rebuild-jt.log (580 MB wasm).

**R4 progress (2026-11-20, second milestone):**
- [x] **Build regression fixed**: the ad-hoc rodata pointer scan that produced 26k bogus
  "extras" was replaced with relocation-derived function pointers; extra ranges are now
  disjoint; block-level AOT chunks straight-line runs every 192 instructions so no wasm
  function exceeds the 50k-local engine limit. Full clean build: 136 parts, 553 MB wasm.
- [x] **fs HLE** (`fs_hle.c`): all 23 `nn::fs` entry points main imports (RomFS reads through
  the Range bridge, in-memory save/temp/cache VFS, mount/open/read/close, save-data probes).
- [x] **vi HLE** (`vi_hle.c`): display/layer/native-window are static host objects; vi:m/vi:s/vi:u
  proxies are no longer used.
- [x] **hid HLE** (`hid_hle.c`): one full-key controller, no shared-memory accessor, no motion.
- [x] **Memory SVCs match the reference**: real QueryMemory map (the SDK's SVC #6 takes the
  address in X2!), alias-region MapPhysicalMemory (VAMM), copy-based stack MapMemory/Unmap,
  StackRegion inside the identity layout, MapPhysicalMemory pages backed from an arena tail.
- [x] **Synchronization SVCs**: svcArbitrateLock/Unlock and WaitProcessWideKeyAtomic/Signal now
  block on a futex-style pthread table; condvar waits re-acquire the mutex.
- [x] **Guest threads run**: two guest threads created and scheduled during startup
  (alias stacks allocated and moved, TLS per thread, SleepThread/ExitThread handled).
- [x] Boot now: nnMain → hid init → applet/oe → fs/romfs → vi → thread manager → NVN init.

**Not completed:**
- [ ] NVN interface HLE (bootstrap + device/window/queue/command buffers) → WebGPU backend.
- [ ] applet/oe proxy ABI (still symbol-stubbed for bring-up).
- [ ] Audio, input mapping, saves persistence (R8).

**Evidence:** `npx playwright test tests/browser/r3.spec.mjs` (pass, boot ~1.3 s to nnMain +
NVN-init fault), `build/wasm/botw_main.wasm` (553 MB), full build log `build/lift/relink13.log`.

**Previous blocker (kept for reference):**
- After the appletOE application-proxy response, the SDK calls a **null guest function pointer** at `sdk+0x54c48` (fault addr 0). The proxy object needs a real host-side implementation (vtable/session ABI), not a generic IPC session. Next: implement the applet proxy and stop returning generic sessions; port `applet`/`oe` HLE from the reference `applet_host.c`/`services.c`.

**Not completed:**
- [ ] applet/oe proxy ABI; fs (`fsp-srv`) and the remaining boot services.
- [ ] `nnMain` entry (main module now loaded/lifted but not yet reached).
- [ ] NVN/WebGPU, shaders, audio, input, saves (R5+).

**Evidence:** `build/wasm/botw_main.{js,wasm,data}` (551 MB wasm), `tests/browser/r3.spec.mjs` (milestone pass), `build/lift/build-all.log`.

---

## R3 — Wasm loader, module execution, first SVCs (milestone)

**Completed:**
- [x] Chunked NSO lifting (`part_NNNN.c`, 1000 functions each) + `make_dispatch.py`.
- [x] BL/branch-target discovery (PLT stubs and local subroutines), transactional instruction emission, fallthrough dispatch at split boundaries.
- [x] sdk module: **133,962 entries**, 102 MB C, **84 MB wasm** + 76 MB preloaded data.
- [x] `runtime/src/loader.c` runs in wasm: 262,781 relocations, 7,953 cross-module, 22 stubs; raw images/tables preloaded at `/data`.
- [x] `nx_boot` enters `_ZN2nn4init5StartEmmPFvvES2_` at `0x4296c50` with guest stack `0x1F000000`.
- [x] SVCs exercised: GetInfo 0x29, QueryMemory 0x06, GetPriority 0x0C, GetThreadId 0x25, ConnectToNamedPort 0x1F (`sm:`), SendSyncRequest 0x21, SignalProcessWideKey 0x1D, Break 0x26.
- [x] Playwright `r3.spec.mjs` asserts the milestone; boot completes in ~2 s.

**Blocker / next:**
- The SDK's `sm:` connection gets a synthetic success but no real IPC reply, so it hits `svcBreak` (reason 0) at `sdk+0x37eba4`. **R4 starts here**: port the HIPC/CMIF IPC server and the services the SDK asks for (sm, set, fs, hid, account, applet, os).
- Captured first HIPC request (TLS at `0x0E000000`): type `6` (REQUEST_CTX), `ndata=10` with the special-handle bit, CMIF `SFCI` header at message `+0x20`, command `0` = sm `Initialize`. The CMIF response header belongs at `+0x10` (see the reference `respond()`); port `ipc.c`'s `parse/respond/dispatch` and start with sm command 0, then command 1 (`GetServiceHandle`) returning move handles.
- `main`/`subsdk0` are not in the boot build yet. Branch-target expansion makes naive lifting ~5× the eh_frame count; refine to **extra entry copies** for cross-function targets (keep eh_frame functions intact) before lifting main.
- Threads: CreateThread returns a handle but no worker runs yet; needed before `nnMain`.

**Evidence:** `npx playwright test tests/browser/r3.spec.mjs` (pass), `build/wasm/botw_sdk.{js,wasm,data}`, `build/lift/build-sdk.log`; full suite 5/5 passing. TLS initialization added (`tpidr_el0`/`tpidrro_el0 = 0x0E000000`) and HIPC logging shows the first `sm: Initialize` request.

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
