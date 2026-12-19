#include "cpu.h"
#include <stdarg.h>
#include <time.h>

uint8_t *nx_mem = NULL;
uint64_t nx_mem_size = 0;
uint32_t *nx_alias_map = NULL;
/* TEMP DEBUG: LightEvent addresses the main thread's job-wait helper parks on. */
uint64_t g_jw_ev[16];
int g_jw_n;

/* Optional bounded memory provenance. Configure while no guest is running.
   Each physical 8-byte cell keeps its own four events: busy cells cannot
   evict an unrelated corrupt slot, and aliases share the same history.
   No guest memory is changed; ordinary stores record intent before writing. */
#define NX_WRITE_TRACE_BYTES 65536u
#define NX_WRITE_TRACE_HISTORY 4u
/* Snapshot is the complete cell after merging one intended store, or a
   post-write observation for host/atomic spans. Kind distinguishes the two.
   The original VA is retained even when an alias selects this physical cell. */
struct NxWriteEvent {
  uint64_t seq, pc, lr, va, snapshot, sp;
  uint32_t size, tid, kind, stack_word;
};
/* A dense ring avoids allocation and hash eviction on the write path.
   Its lock protects metadata only; it does not synchronize guest accesses.
   Four events bound both memory use and the fault report for one cell. */
struct NxWriteCell {
  unsigned char lock;
  unsigned next;
  struct NxWriteEvent events[NX_WRITE_TRACE_HISTORY];
};
static struct NxWriteCell nx_write_cells[NX_WRITE_TRACE_BYTES / 8];
static unsigned nx_hkpool_log; /* TEMP DEBUG */
/* Gaps in one cell's sequence are normal: numbering is shared by all cells. */
static uint64_t nx_write_base, nx_write_end, nx_write_seq;
volatile unsigned nx_write_trace_enabled;
/* An optional spill offset is diagnostic configuration, not an ABI claim.
   Sample only identity-mapped stack bytes; unsupported addresses stay unknown. */
static uint32_t nx_write_stack_offset = UINT32_MAX;
int nx_write_trace_stack_offset(uint32_t offset) {
  if ((offset & 3u) || offset > 0xffcu) return -1;
  nx_write_stack_offset = offset;
  fprintf(stderr, "[write-trace] stack_offset_u32=%#x\n", offset);
  return 0;
}


/* Require complete aligned cells so snapshots never read outside the range.
   The configured address is physical: virtual aliases are resolved on access.
   Disabling or rejecting a range never writes into the guest arena.
   Enable last, before any guest threads start reading the configuration. */
int nx_write_trace_config(uint32_t physical_base, uint32_t bytes) {
  /* Configuration is a pre-boot ABI, not a concurrent reconfiguration API.
     Invalid ranges leave tracing disabled rather than changing guest state. */
  nx_write_trace_enabled = 0;
  if (!bytes) return 0;
  if ((physical_base & 7u) || (bytes & 7u) || bytes > NX_WRITE_TRACE_BYTES ||
      (uint64_t)physical_base + bytes > NX_ALIAS_BASE) {
    fprintf(stderr, "[write-trace] invalid base_phys=%#x bytes_u32=%u\n", physical_base, bytes);
    return -1;
  }
  memset(nx_write_cells, 0, sizeof nx_write_cells);
  nx_write_base = physical_base; nx_write_end = (uint64_t)physical_base + bytes;
  nx_write_seq = 0;
  nx_write_stack_offset = UINT32_MAX;
  nx_write_trace_enabled = 1;
  fprintf(stderr, "[write-trace] armed base_phys=%#x bytes_u32=%u history_u32=%u\n",
          physical_base, bytes, NX_WRITE_TRACE_HISTORY);
  return 0;
}

/* Callers validate the dense cell index before entering this hot helper.
   Context fields are sampled at the writer hook, not at fault-report time.
   The global sequence distinguishes repeated writes with equal data values.
   It is an observation order, not a cross-thread completion guarantee. */
static void nx_write_trace_append(Ctx *c, uint64_t va, uint64_t cell,
                                  uint64_t snapshot, unsigned size, unsigned kind) {
  struct NxWriteCell *slot = &nx_write_cells[(cell - nx_write_base) / 8];
  /* The selected stack word is captured at the write, not read after the
     frame has returned. Bounds checks keep diagnostics from raising a fault. */
  uint32_t stack_word = UINT32_MAX;
  uint64_t sp = c->sp;
  if (nx_write_stack_offset != UINT32_MAX && sp >= NX_NULL_PAGE &&
      sp < nx_mem_size && nx_mem_size - sp >= 4 &&
      nx_write_stack_offset <= nx_mem_size - sp - 4 &&
      sp + nx_write_stack_offset < NX_ALIAS_BASE)
    memcpy(&stack_word, nx_mem + sp + nx_write_stack_offset, 4);

  /* Only metadata is locked. Never hold this lock across guest execution,
     address translation, or logging; another guest can still write memory. */
  while (__atomic_test_and_set(&slot->lock, __ATOMIC_ACQUIRE)) {}
  struct NxWriteEvent *event = &slot->events[slot->next++ % NX_WRITE_TRACE_HISTORY];
  *event = (struct NxWriteEvent){
    .seq = __atomic_add_fetch(&nx_write_seq, 1, __ATOMIC_RELAXED),
    .pc = c->pc, .lr = c->x[30], .va = va, .snapshot = snapshot,
    .size = size, .tid = nx_host_tid(), .kind = kind, .sp = sp, .stack_word = stack_word,
  };
  __atomic_clear(&slot->lock, __ATOMIC_RELEASE);
  if ((cell == 0xed1f058ull || cell == 0xed1f010ull) &&
      __atomic_fetch_add(&nx_hkpool_log, 1, __ATOMIC_RELAXED) < 40)
    fprintf(stderr, "[hkw] cell=%#llx pc=%#llx lr=%#llx size=%u value=%#llx tid=%u sp=%#llx x0=%#llx x1=%#llx x2=%#llx\n",
            (unsigned long long)cell, (unsigned long long)c->pc,
            (unsigned long long)c->x[30], size,
            (unsigned long long)snapshot, nx_host_tid(),
            (unsigned long long)c->sp, (unsigned long long)c->x[0],
            (unsigned long long)c->x[1], (unsigned long long)c->x[2]);
}

/* Lifted SIMD stores arrive as two eight-byte halves via nx_st128.
   Null-page stores are discarded by the runtime and must not claim a writer.
   Low-bit range rejection is only an optimization; nx_g2p owns translation.
   Preserve the original tagged/alias VA in the resulting metadata. */
void nx_write_trace_store(Ctx *c, uint64_t va, unsigned size, uint64_t value) {
  if (!nx_write_trace_enabled || !size || size > 8 || nx_on_null_page(va, size)) return;
  uint64_t low = (uint32_t)va;
  /* Most stores are unrelated. Avoid translation and history scans unless
     the VA intersects the configured range or could be its virtual alias. */
  if (low < NX_ALIAS_BASE && (low >= nx_write_end || low + size <= nx_write_base)) return;
  uint64_t physical = nx_g2p(va, size, c->pc);
  uint64_t end = physical + size;
  if (end <= nx_write_base || physical >= nx_write_end) return;
  uint64_t first = physical > nx_write_base ? physical : nx_write_base;
  uint64_t limit = end < nx_write_end ? end : nx_write_end;
  /* A partial or unaligned store may touch two physical cells. Merge only
     the bytes it intends to replace, retaining the untouched byte values. */
  for (uint64_t cell = first & ~7ull; cell < limit; cell += 8) {
    uint64_t snapshot = nx_phys64(cell);
    uint64_t begin = cell > physical ? cell : physical;
    uint64_t stop = cell + 8 < end ? cell + 8 : end;
    unsigned n = (unsigned)(stop - begin);
    memcpy((uint8_t *)&snapshot + begin - cell,
           (const uint8_t *)&value + begin - physical, n);
    nx_write_trace_append(c, va + begin - physical, cell, snapshot, n, 0);
  }
}

/* The caller supplies the destination it already resolved for its write.
   Reusing that physical address avoids reinterpreting a host buffer as a VA.
   Invalid spans yield no observation; the write path owns guest fault policy.
   Sample the destination, so source-scan budgets cannot hide a late overwrite. */
void nx_write_trace_span(Ctx *c, uint64_t va, uint64_t physical,
                         size_t bytes, unsigned kind) {
  if (!nx_write_trace_enabled || !bytes || physical >= nx_mem_size ||
      bytes > nx_mem_size - physical) return;
  uint64_t end = physical + bytes;
  if (end <= nx_write_base || physical >= nx_write_end) return;
  uint64_t first = physical > nx_write_base ? physical : nx_write_base;
  uint64_t limit = end < nx_write_end ? end : nx_write_end;
  /* Host copies/fills and successful atomics are sampled after completion.
     Clamp to the watched range, so a multi-megabyte copy costs at most 64 KiB.
     kind: 1=exclusive, 2=host copy/fill, 3=file read, 4=NVN, 5=MapMemory. */
  for (uint64_t cell = first & ~7ull; cell < limit; cell += 8) {
    uint64_t begin = cell > physical ? cell : physical;
    uint64_t stop = cell + 8 < end ? cell + 8 : end;
    nx_write_trace_append(c, va + begin - physical, cell, nx_phys64(cell),
                          (unsigned)(stop - begin), kind);
  }
}

/* Resolve without raising another guest fault from the reporting path.
   Print oldest retained events first, after copying each ring under its lock.
   An empty cell means no covered write was observed, not proof of no writer.
   Reading history does not advance its cursor or change guest bytes. */
void nx_write_trace_dump(uint64_t va, size_t bytes) {
  if (!nx_write_trace_enabled || !bytes) return;
  uint64_t physical = (uint32_t)va;
  /* A fault dump must not fault again while resolving an unmapped alias.
     The dump is bounded to eight cells even if the caller gives a large span. */
  if (physical >= NX_ALIAS_BASE) {
    if (!nx_alias_map) return;
    uint32_t page = nx_alias_map[(physical - NX_ALIAS_BASE) >> 12];
    if (page == NX_PAGE_UNMAPPED) return;
    physical = page + (physical & 0xfffull);
  }
  if (physical < nx_write_base || physical >= nx_write_end) return;
  uint64_t limit = physical + (bytes < 64 ? bytes : 64);
  if (limit > (physical & ~7ull) + 64) limit = (physical & ~7ull) + 64;
  if (limit > nx_write_end) limit = nx_write_end;
  for (uint64_t cell = physical & ~7ull; cell < limit; cell += 8) {
    struct NxWriteCell *slot = &nx_write_cells[(cell - nx_write_base) / 8];
    struct NxWriteEvent events[NX_WRITE_TRACE_HISTORY];
    /* Copy one consistent cell history, then release its lock before I/O.
       Sequence numbers order observed metadata, not architectural completion. */
    while (__atomic_test_and_set(&slot->lock, __ATOMIC_ACQUIRE)) {}
    unsigned next = slot->next, n = next < NX_WRITE_TRACE_HISTORY ? next : NX_WRITE_TRACE_HISTORY;
    memcpy(events, slot->events, sizeof events);
    __atomic_clear(&slot->lock, __ATOMIC_RELEASE);
    if (!n) fprintf(stderr, "[write-last] cell_phys=%#llx events_u32=0\n", (unsigned long long)cell);
    for (unsigned i = 0; i < n; i++) {
      struct NxWriteEvent *e = &events[(next - n + i) % NX_WRITE_TRACE_HISTORY];
      fprintf(stderr, "[write-last] cell_phys=%#llx seq_u64=%llu va=%#llx size_u32=%u snapshot_u64=%#llx kind_u32=%u pc_va=%#llx lr_va=%#llx tid_u32=%u sp_va=%#llx stack_off_u32=%#x stack_word_u32=%#x\n",
              (unsigned long long)cell, (unsigned long long)e->seq,
              (unsigned long long)e->va, e->size, (unsigned long long)e->snapshot, e->kind,
              (unsigned long long)e->pc, (unsigned long long)e->lr, e->tid,
              (unsigned long long)e->sp, nx_write_stack_offset, e->stack_word);
    }
  }
}

int nx_mem_init(size_t bytes) {
  nx_mem = (uint8_t *)calloc(1, bytes);
  if (!nx_mem) return -1;
  nx_mem_size = bytes;
  nx_alias_map = (uint32_t *)malloc(sizeof(uint32_t) * NX_ALIAS_PAGES);
  if (!nx_alias_map) { free(nx_mem); nx_mem = NULL; return -1; }
  for (size_t i = 0; i < NX_ALIAS_PAGES; i++) nx_alias_map[i] = NX_PAGE_UNMAPPED;
  return 0;
}

void nx_mem_free(void) {
  free(nx_mem); nx_mem = NULL; nx_mem_size = 0;
  free(nx_alias_map); nx_alias_map = NULL;
}

// The wasm boot defines this; native test runners link without it.
__attribute__((weak)) Ctx *nx_cur_ctx;
/* Fault dumps must describe the thread that faulted: guest threads are host
   pthreads, so keep the last Ctx seen by nx_tick per thread. */
static __thread Ctx *nx_tls_ctx;
__attribute__((weak)) void nx_fault(uint64_t addr, size_t size, uint64_t pc, const char *what) {
  fprintf(stderr, "[nx] guest memory fault: %s addr=%#llx size=%zu pc=%#llx\n",
          what ? what : "?", (unsigned long long)addr, size, (unsigned long long)pc);
  if (nx_tls_ctx || nx_cur_ctx) {
    Ctx *c = nx_tls_ctx ? nx_tls_ctx : nx_cur_ctx;
    fprintf(stderr, "[nx] regs x0=%#llx x1=%#llx x19=%#llx x20=%#llx x21=%#llx x22=%#llx lr=%#llx\n",
            (unsigned long long)c->x[0], (unsigned long long)c->x[1],
            (unsigned long long)c->x[19], (unsigned long long)c->x[20],
            (unsigned long long)c->x[21], (unsigned long long)c->x[22],
            (unsigned long long)c->x[30]);
    fprintf(stderr, "[nx] more x8=%#llx x9=%#llx x10=%#llx x11=%#llx x23=%#llx x24=%#llx sp=%#llx\n",
            (unsigned long long)c->x[8], (unsigned long long)c->x[9],
            (unsigned long long)c->x[10], (unsigned long long)c->x[11],
            (unsigned long long)c->x[23], (unsigned long long)c->x[24],
            (unsigned long long)c->sp);
    fprintf(stderr, "[nx] tail x25=%#llx x26=%#llx x27=%#llx x28=%#llx\n",
            (unsigned long long)c->x[25], (unsigned long long)c->x[26],
            (unsigned long long)c->x[27], (unsigned long long)c->x[28]);
    if (pc == 0x3041c08ull) { /* TEMP DEBUG: Havok string-map pool lookup. */
      uint64_t thisp = 0;
      memcpy(&thisp, nx_mem + c->sp + 0x10, 8);
      uint64_t pool = 0;
      if (thisp && thisp + 0x100 <= nx_mem_size) memcpy(&pool, nx_mem + thisp + 0xf8, 8);
      fprintf(stderr, "[nx] havok this=%#llx pool=%#llx sp=%#llx x19=%#llx\n",
              (unsigned long long)thisp, (unsigned long long)pool,
              (unsigned long long)c->sp, (unsigned long long)c->x[19]);
      if (thisp && thisp + 0x100 <= nx_mem_size) {
        nx_write_trace_dump(thisp + 0xf8, 0x20);
        for (int i = -2; i < 8; i++) {
          uint64_t w; memcpy(&w, nx_mem + thisp + 0xf8 + (int64_t)i * 8, 8);
          fprintf(stderr, "[nx]   this+%#x=%#llx\n", 0xf8 + i * 8, (unsigned long long)w);
        }
      }
    }
    if (pc == 0x2ed479cull) { /* TEMP DEBUG: TLS value's +0x58 object. */
      uint64_t p = c->x[0];
      fprintf(stderr, "[nx] tls-obj p=%#llx\n", (unsigned long long)p);
      if (p && p + 0x80 <= nx_mem_size) {
        for (int i = -4; i < 16; i++) {
          uint64_t w; memcpy(&w, nx_mem + p + (int64_t)i * 8, 8);
          fprintf(stderr, "[nx]   tls-obj[%+#x]=%#llx\n", i * 8, (unsigned long long)w);
        }
      }
    }
    if (pc == 0x3040f34ull) { /* TEMP DEBUG: wild call through [[x27]+0x70]. */
      uint64_t p27 = c->x[27];
      if (p27 && p27 + 8 <= nx_mem_size) {
        uint64_t vt = 0; memcpy(&vt, nx_mem + p27, 8);
        fprintf(stderr, "[nx] x27 obj=%#llx vt=%#llx\n",
                (unsigned long long)p27, (unsigned long long)vt);
        if (vt >= 0x1000000ull && vt + 0x90 <= nx_mem_size) {
          for (int i = 0; i < 18; i++) {
            uint64_t w; memcpy(&w, nx_mem + vt + (uint64_t)i * 8, 8);
            fprintf(stderr, "[nx]   x27vt[%#x]=%#llx\n", i * 8, (unsigned long long)w);
          }
        }
      }
    }
    /* Preserve the faulting record's last writers independently of log quotas.
       x23 points sixteen bytes past the record in the diagnosed consumer. */
    if (c->x[23] >= 0x10)
      nx_write_trace_dump(c->x[23] - 0x10, 24);
    { /* TEMP DEBUG: last consumer dispatches of this faulting host thread. */
      extern void nx_dump_entry_ring(void) __attribute__((weak));
      if (nx_dump_entry_ring) nx_dump_entry_ring();
      extern void nx_dump_descriptor_ring(void) __attribute__((weak));
      if (nx_dump_descriptor_ring) nx_dump_descriptor_ring();
    }
    { /* TEMP DEBUG: object behind an indirect call through [[x25]]+0x38
         (title-scene fault at 0x24eef84). Dump the element and its slot. */
      uint64_t x25 = c->x[25], x23 = c->x[23];
      if (x25 && x25 + 0x40 <= nx_mem_size) {
        uint64_t vt = 0; memcpy(&vt, nx_mem + x25, 8);
        uint64_t slot = 0;
        if (vt && vt + 0x40 <= nx_mem_size) memcpy(&slot, nx_mem + vt + 0x38, 8);
        fprintf(stderr, "[nx] x25 obj=%#llx [0]=%#llx [vt+0x38]=%#llx\n",
                (unsigned long long)x25, (unsigned long long)vt, (unsigned long long)slot);
        for (int i = 0; i < 6 && x25 + (uint64_t)i * 8 + 8 <= nx_mem_size; i++) {
          uint64_t w; memcpy(&w, nx_mem + x25 + (uint64_t)i * 8, 8);
          fprintf(stderr, "[nx]   x25[%d]=%#llx\n", i, (unsigned long long)w);
        }
        /* TEMP DEBUG: x25 is bit0-tagged; the aligned allocation at x25&~7
           contains a second vtable-shaped word at +8. Dump that live table to
           distinguish a deliberate interior/tagged pointer from stale data. */
        if (x25 & 1ull) {
          uint64_t obj = x25 & ~7ull, base_vt = 0;
          if (obj && obj + 0x20 <= nx_mem_size) memcpy(&base_vt, nx_mem + obj + 8, 8);
          fprintf(stderr, "[nx] tagged-aligned obj=%#llx vtable_va=%#llx\n",
                  (unsigned long long)obj, (unsigned long long)base_vt);
          if (base_vt >= 0x1000000ull && base_vt + 0x60 <= nx_mem_size) {
            for (int i = 0; i < 12; i++) {
              uint64_t w; memcpy(&w, nx_mem + base_vt + (uint64_t)i * 8, 8);
              fprintf(stderr, "[nx]   vtable[%#x]=%#llx\n", i * 8, (unsigned long long)w);
            }
          }
        }
      } else {
        fprintf(stderr, "[nx] x25 obj=%#llx (out of range)\n", (unsigned long long)x25);
      }
      if (x23 >= 0x20 && x23 + 0x10 <= nx_mem_size) {
        for (int i = 0; i < 6; i++) {
          uint64_t w; memcpy(&w, nx_mem + x23 - 0x20 + (uint64_t)i * 8, 8);
          fprintf(stderr, "[nx]   elem[%#llx]=%#llx\n",
                  (unsigned long long)(x23 - 0x20 + (uint64_t)i * 8), (unsigned long long)w);
        }
      }
      { /* Aligned window around the object pointer: distinguishes a tagged
           pointer from a genuinely odd address. */
        uint64_t base = x25 & ~7ull;
        if (base && base + 0x40 <= nx_mem_size) {
          for (int i = 0; i < 8; i++) {
            uint64_t w; memcpy(&w, nx_mem + base + (uint64_t)i * 8, 8);
            fprintf(stderr, "[nx]   obj[%#llx]=%#llx\n",
                    (unsigned long long)(base + (uint64_t)i * 8), (unsigned long long)w);
          }
        }
      }
    }
    uint64_t obj = c->x[21];
    if (obj && obj + 8 <= nx_mem_size) {
      uint64_t vt = 0; memcpy(&vt, nx_mem + obj, 8);
      uint64_t m60 = 0;
      if (vt && vt + 0x68 <= nx_mem_size) memcpy(&m60, nx_mem + vt + 0x60, 8);
      fprintf(stderr, "[nx] x21 obj=%#llx vtable=%#llx vt+0x60=%#llx\n",
              (unsigned long long)obj, (unsigned long long)vt, (unsigned long long)m60);
      if (obj + 0x48 <= nx_mem_size) {
        fprintf(stderr, "[nx] x21[0..] = %#llx %#llx %#llx %#llx %#llx %#llx %#llx %#llx\n",
                (unsigned long long)*(uint64_t *)(nx_mem + obj),
                (unsigned long long)*(uint64_t *)(nx_mem + obj + 8),
                (unsigned long long)*(uint64_t *)(nx_mem + obj + 0x10),
                (unsigned long long)*(uint64_t *)(nx_mem + obj + 0x18),
                (unsigned long long)*(uint64_t *)(nx_mem + obj + 0x20),
                (unsigned long long)*(uint64_t *)(nx_mem + obj + 0x28),
                (unsigned long long)*(uint64_t *)(nx_mem + obj + 0x30),
                (unsigned long long)*(uint64_t *)(nx_mem + obj + 0x38));
      }
    }
    uint64_t fp = c->x[29];
    for (int i = 0; i < 12 && fp && fp + 16 <= nx_mem_size; i++) {
      uint64_t prev, ret;
      memcpy(&prev, nx_mem + fp, 8); memcpy(&ret, nx_mem + fp + 8, 8);
      fprintf(stderr, "[nx]   frame[%d] fp=%#llx ret=%#llx\n", i,
              (unsigned long long)fp, (unsigned long long)ret);
      { /* TEMP DEBUG: saved-register window for the frame */
        uint64_t lo = fp > 0x40 ? fp - 0x40 : 0;
        for (uint64_t a = lo; a < fp + 0x10 && a + 8 <= nx_mem_size; a += 8) {
          uint64_t w; memcpy(&w, nx_mem + a, 8);
          fprintf(stderr, "[nx]     [%#llx]=%#llx\n", (unsigned long long)a, (unsigned long long)w);
        }
      }
      if (prev <= fp) break;
      fp = prev;
    }
  }
  abort();
}

void nx_unsupported(Ctx *c, uint64_t pc, uint32_t word, const char *what) {
  fprintf(stderr, "[nx] unsupported instruction at %#llx: %s word=%08x x0=%#llx x1=%#llx sp=%#llx\n",
          (unsigned long long)pc, what ? what : "?", word,
          (unsigned long long)c->x[0], (unsigned long long)c->x[1], (unsigned long long)c->sp);
  abort();
}

__attribute__((weak)) void nx_dispatch(Ctx *c) {
  fprintf(stderr, "[nx] indirect branch to unlifted guest address %#llx (pc=%#llx)\n",
          (unsigned long long)c->nx_next, (unsigned long long)c->pc);
  abort();
}

uint64_t nx_read_counter(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  uint64_t ns = (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
  // Horizon's CNTFRQ is 19.2 MHz: 192 ticks per 10 microseconds.
  return ns * 192ull / 10000ull;
}

uint64_t nx_steps = 0;
uint64_t nx_step_limit = 200000000000ull;
/* Exclusive stores aimed at the null page (see nx_excl_store in nx_ops.h). */
unsigned long nx_excl_null_n = 0;
__attribute__((weak)) void nx_dump_threads(void) {}

/* TEMP DEBUG: last failing readiness check in the startup flow machine's
   state-8 chain (read by the [fl] entry probe in overrides.c). */
uint64_t nx_flow_fail_pc, nx_flow_fail_w0, nx_flow_fail_x8, nx_flow_fail_x19;
unsigned nx_flow_fail_n;

void nx_tick(Ctx *c, uint64_t pc) {
  nx_tls_ctx = c;
  if (pc == 0x24eef68ull || pc == 0x24eef6cull || pc == 0x24eef84ull) {
    /* TEMP DEBUG: title-scene indirect call [[x25]]+0x38 (fault at
       0x24eef84). Capture suspicious element pointers (misaligned or whose
       first word is not a plausible image vtable) and a few normal samples,
       comparing the guest load with the raw backing bytes. */
    uint64_t x25 = c->x[25];
    uint64_t peek = 0;
    if (x25 && x25 + 8 <= nx_mem_size) memcpy(&peek, nx_mem + x25, 8);
    int odd = (x25 & 7) != 0;
    int badpeek = (peek < 0x01000000ull || peek > 0x3e0e988ull);
    static unsigned n, bad;
    if ((odd || badpeek) && bad++ < 40)
      fprintf(stderr, "[ic2] BAD pc=%#llx x23=%#llx x25=%#llx peek=%#llx x8=%#llx x22=%#x st=%u tid=%u\n",
              (unsigned long long)pc, (unsigned long long)c->x[23],
              (unsigned long long)x25, (unsigned long long)peek,
              (unsigned long long)c->x[8], (unsigned)c->x[22],
              (unsigned)(*(volatile uint32_t *)(nx_mem + 0x3c9f420ull)), nx_host_tid());
    else if (n++ < 8)
      fprintf(stderr, "[ic2] pc=%#llx x23=%#llx x25=%#llx peek=%#llx x8=%#llx x22=%#x st=%u tid=%u\n",
              (unsigned long long)pc, (unsigned long long)c->x[23],
              (unsigned long long)x25, (unsigned long long)peek,
              (unsigned long long)c->x[8], (unsigned)c->x[22],
              (unsigned)(*(volatile uint32_t *)(nx_mem + 0x3c9f420ull)), nx_host_tid());
  }
  if (pc == 0x1e1d0ecull || pc == 0x1e1d100ull) {
    static unsigned pp;
    if (pp++ < 24)
      fprintf(stderr, "[rpt] pc=%#llx x0=%#llx x1=%#llx x8=%#llx x28=%#llx req=%#llx name=%02x%02x%02x%02x st=%u tid=%u\n",
              (unsigned long long)pc, (unsigned long long)c->x[0],
              (unsigned long long)c->x[1], (unsigned long long)c->x[8],
              (unsigned long long)c->x[28],
              (unsigned long long)nx_ld64(c, 0x3c9ed98ull),
              (unsigned)nx_ld8(c, nx_ld64(c, 0x3c9ed98ull)),
              (unsigned)nx_ld8(c, nx_ld64(c, 0x3c9ed98ull) + 1),
              (unsigned)nx_ld8(c, nx_ld64(c, 0x3c9ed98ull) + 2),
              (unsigned)nx_ld8(c, nx_ld64(c, 0x3c9ed98ull) + 3),
              (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
  }
  { /* TEMP DEBUG: the state-8 chain does `bl check; tbz w0,#0,0x1e3ab30`.
       The tbz is a backward branch, so nx_tick fires at it with the check
       result still in w0. Record the last failed check (call target decoded
       from the preceding BL so unrelated ticks do not pollute the record). */
    if (pc >= 0x1e3bb00ull && pc < 0x1e3c500ull && (c->x[0] & 1) == 0) {
      uint32_t w = 0;
      int is_bl = 0;
      if (pc >= 4 && pc <= nx_mem_size) {
        memcpy(&w, nx_mem + pc - 4, 4);
        if ((w >> 26) == 0x25u) {              /* BL */
          int64_t off = (int64_t)(w & 0x03ffffffu);
          if (off & 0x02000000) off |= ~0x03ffffffLL;
          uint64_t t = (uint64_t)((int64_t)(pc - 4) + off * 4);
          is_bl = t == 0x2c72c50ull || t == 0x2c72da0ull ||
                  t == 0x1b605e0ull || t == 0x2c718f0ull;
        }
      }
      if (is_bl) {
        nx_flow_fail_pc = pc;
        nx_flow_fail_w0 = c->x[0];
        nx_flow_fail_x8 = c->x[8];
        nx_flow_fail_x19 = c->x[19];
        nx_flow_fail_n++;
      }
    }
  }
  { /* TEMP DEBUG: XLNK relocation loop bound */
    static unsigned ln;
    if (pc == 0x233f4a0ull && ln < 12) {
      ln++;
      uint32_t hdr = 0;
      if (c->x[20] && c->x[20] + 0x40 <= nx_mem_size) memcpy(&hdr, nx_mem + c->x[20] + 0x3c, 4);
      fprintf(stderr, "[xloop] i=%#llx bound=%#llx x22=%#llx [x22]=%#x x20=%#llx x24=%#llx hdr3c=%#x\n",
              (unsigned long long)c->x[11], (unsigned long long)c->x[12],
              (unsigned long long)c->x[22],
              (unsigned)(c->x[22] + 4 <= nx_mem_size ? *(uint32_t *)(nx_mem + c->x[22]) : 0),
              (unsigned long long)c->x[20], (unsigned long long)c->x[24], hdr);
    }
  }
  { /* TEMP DEBUG: InternalCriticalSectionImplByHorizon::Enter slow path. */
    static unsigned cs;
    if ((pc == 0x432f7dcull || pc == 0x432f7f8ull) && cs++ < 60)
      fprintf(stderr, "[cs] pc=%#llx x8=%#llx x9=%#llx x19=%#llx x20=%#llx "
                      "word=%#x tls=%#llx tro=%#llx\n",
              (unsigned long long)pc, (unsigned long long)c->x[8],
              (unsigned long long)c->x[9], (unsigned long long)c->x[19],
              (unsigned long long)c->x[20],
              (unsigned)(c->x[19] + 4 <= nx_mem_size ? nx_ld32(c, c->x[19]) : 0u),
              (unsigned long long)c->tpidr_el0, (unsigned long long)c->tpidrro_el0);
  }
  { /* TEMP DEBUG: sdk condvar Wait helper ownership checks (VA 0x432f1a0). */
    static unsigned on, oo;
    if (pc == 0x432f1ccull && on < 400) {
      on++;
      uint32_t owner = (uint32_t)c->x[21], cur = (uint32_t)c->x[8];
      if (owner != cur || on <= 40)
        fprintf(stderr, "[ownx] %s tid=%u%s owner=%#x cur=%#x mu=%#llx cv=%#llx tro=%#llx sp=%#llx\n",
                owner != cur ? "MISMATCH" : "ok",
                nx_host_tid(), nx_is_boot_thread() ? "M" : "",
                owner, cur, (unsigned long long)c->x[20],
                (unsigned long long)c->x[19],
                (unsigned long long)c->tpidrro_el0, (unsigned long long)c->sp);
    }
    if (pc == 0x432f1ecull && oo < 400) {
      oo++;
      fprintf(stderr, "[owns] tid=%u%s ret=%#llx mu=%#llx cv=%#llx tro=%#llx sp=%#llx\n",
              nx_host_tid(), nx_is_boot_thread() ? "M" : "",
              (unsigned long long)(uint32_t)c->x[0],
              (unsigned long long)c->x[20], (unsigned long long)c->x[19],
              (unsigned long long)c->tpidrro_el0, (unsigned long long)c->sp);
    }
  }
  { /* TEMP DEBUG: Yaz0 streaming decoder tail (every return). */
    static unsigned yt;
    if (pc == 0x291fb14ull && nx_ld32(c, c->x[19] + 0x188) == 0x1d8102u && yt++ < 40) {
      uint64_t st = c->x[19];
      int ok = st && st + 0x1a0 <= nx_mem_size;
      fprintf(stderr, "[yzend] tid=%u%s st=%#llx w1=%#llx x8=%#llx x9=%#llx cnt=%#x out=%#x hpos=%#x dst=%#llx\n",
              nx_host_tid(), nx_is_boot_thread() ? "M" : "",
              (unsigned long long)st, (unsigned long long)c->x[1],
              (unsigned long long)c->x[8], (unsigned long long)c->x[9],
              (unsigned)(ok ? nx_ld32(c, st + 0x108) : 0u),
              (unsigned)(ok ? nx_ld32(c, st + 0x10c) : 0u),
              (unsigned)(ok ? nx_ld8(c, st + 0x11a) : 0u),
              (unsigned long long)(ok ? nx_ld64(c, st + 0x100) : 0ull));
    }
  }
  { /* TEMP DEBUG: Yaz0 streaming decoder error path (st+0x190 = -1/-2). */
    static unsigned ye;
    if (pc == 0x291fb84ull && ye++ < 40) {
      uint64_t st = c->x[19];
      int ok = st && st + 0x1a0 <= nx_mem_size;
      fprintf(stderr, "[yzerr] tid=%u%s code=%#llx st=%#llx w1=%#llx x8=%#llx cnt=%#x out=%#x size=%#x hpos=%#x lr=%#llx\n",
              nx_host_tid(), nx_is_boot_thread() ? "M" : "",
              (unsigned long long)c->x[9], (unsigned long long)st,
              (unsigned long long)c->x[1], (unsigned long long)c->x[8],
              (unsigned)(ok ? nx_ld32(c, st + 0x108) : 0u),
              (unsigned)(ok ? nx_ld32(c, st + 0x10c) : 0u),
              (unsigned)(ok ? nx_ld32(c, st + 0x188) : 0u),
              (unsigned)(ok ? nx_ld8(c, st + 0x11a) : 0u),
              (unsigned long long)c->x[30]);
    }
  }
  { /* TEMP DEBUG: Yaz0 symbol stream for the SLink2DB buffer */
    static unsigned sn;
    if (pc == 0x291faf4ull && c->x[11] >= 0xa93b17a0ull && c->x[11] < 0xa93b17a0ull + 0x1000ull && sn < 160) {
      sn++;
      fprintf(stderr, "[sy] off=%#llx type=%#llx len=%#llx dist=%#llx flag=%#llx byte=%#llx b15=%#llx tls=%#llx obj=%#llx\n",
              (unsigned long long)(c->x[11] - 0xa93b17a0ull),
              (unsigned long long)c->x[16], (unsigned long long)c->x[17],
              (unsigned long long)c->x[14], (unsigned long long)c->x[13],
              (unsigned long long)c->x[12], (unsigned long long)c->x[15],
              (unsigned long long)c->tpidrro_el0, (unsigned long long)c->x[19]);
    }
  }
  { /* TEMP DEBUG: task run loop entry. */
    static unsigned re;
    if (pc == 0x225f00cull && re < 24) {
      re++;
      uint64_t q = c->x[0];
      fprintf(stderr, "[rt] tid=%u run q=%#llx hd=%#llx tl=%#llx x1=%#llx x2=%#llx lr=%#llx sp=%#llx\n",
              nx_host_tid(), (unsigned long long)q,
              (unsigned long long)(q ? nx_ld64(c, q + 0x78) : 0),
              (unsigned long long)(q ? nx_ld64(c, q + 0x80) : 0),
              (unsigned long long)c->x[1], (unsigned long long)c->x[2],
              (unsigned long long)c->x[30], (unsigned long long)c->sp);
    }
  }
  { /* TEMP DEBUG: main-thread task run loop (entry and link walk). */
    static unsigned rn;
    if ((pc == 0x225f024ull || pc == 0x225f0bcull || pc == 0x225f0a0ull) && rn < 40) {
      rn++;
      uint64_t q = c->x[19], n = c->x[0];
      uint64_t root = 0, tail = 0, n0 = 0, n8v = 0, n18 = 0;
      if (q && q + 0x90 <= nx_mem_size) {
        root = nx_ld64(c, q + 0x78);
        tail = nx_ld64(c, q + 0x80);
      }
      if (n && n < 0x1000) n = 0; /* mapped-null reads as zero */
      if (n && n + 0x20 <= nx_mem_size) {
        n0 = nx_ld64(c, n);
        n8v = nx_ld64(c, n + 8);
        n18 = nx_ld64(c, n + 0x18);
      }
      fprintf(stderr, "[rt] pc=%#llx x0=%#llx [x0]=%#llx [x0+8]=%#llx [x0+0x18]=%#llx root=%#llx tail=%#llx x21=%#llx x22=%#llx\n",
              (unsigned long long)pc, (unsigned long long)n,
              (unsigned long long)n0, (unsigned long long)n8v, (unsigned long long)n18,
              (unsigned long long)root, (unsigned long long)tail,
              (unsigned long long)c->x[21], (unsigned long long)c->x[22]);
    }
  }
  { /* TEMP DEBUG: main-thread queue run loop walking a broken list. */
    static unsigned qn;
    if (pc == 0x225f0ecull && qn < 12) {
      qn++;
      uint64_t q = c->x[19], node = c->x[0];
      uint64_t hd = 0, tl = 0, off = 0, n8 = 0;
      if (q && q + 0x98 <= nx_mem_size) {
        memcpy(&hd, nx_mem + q + 0x78, 8);
        memcpy(&tl, nx_mem + q + 0x80, 8);
        memcpy(&off, nx_mem + q + 0x8c, 4);
      }
      if (node && node + 0x10 <= nx_mem_size) memcpy(&n8, nx_mem + node + 8, 8);
      fprintf(stderr, "[qrun] tid=%u%s q=%#llx vt=%#llx hd=%#llx tl=%#llx off=%#llx node=%#llx n8=%#llx x20=%#llx x21=%#llx x22=%#llx x23=%#llx sp=%#llx\n",
              nx_host_tid(), nx_is_boot_thread() ? "M" : "",
              (unsigned long long)q,
              (unsigned long long)(q ? nx_ld64(c, q) : 0),
              (unsigned long long)hd, (unsigned long long)tl, (unsigned long long)off,
              (unsigned long long)node, (unsigned long long)n8,
              (unsigned long long)c->x[20],
              (unsigned long long)c->x[21], (unsigned long long)c->x[22],
              (unsigned long long)c->x[23], (unsigned long long)c->sp);
      if (qn == 1 && q) {
        for (unsigned i = 0; i < 0x110; i += 8)
          fprintf(stderr, "[qobj] +%#04x = %#llx\n", i * 1u,
                  (unsigned long long)nx_ld64(c, q + i));
      }
    }
  }
  { /* TEMP DEBUG: job-wait helper object (waits on LightEvents at obj+0x170). */
    static unsigned jw;
    if (pc == 0x2506d88ull && jw++ < 2) {
      uint64_t o = c->x[0];
      fprintf(stderr, "[jw] obj=%#llx vt=%#llx count=%lld arr=%#llx flag9c=%#x b0=%#llx\n",
              (unsigned long long)o,
              (unsigned long long)nx_ld64(c, o),
              (long long)(int32_t)nx_ld32(c, o + 0x78),
              (unsigned long long)nx_ld64(c, o + 0x80),
              (unsigned)nx_ld8(c, o + 0x9c),
              (unsigned long long)nx_ld64(c, o + 0xb0));
      for (unsigned i = 0; i < 0x110; i += 8)
        fprintf(stderr, "[jwo] +%#04x = %#llx\n", i, (unsigned long long)nx_ld64(c, o + i));
      int32_t n = (int32_t)nx_ld32(c, o + 0x78);
      uint64_t arr = nx_ld64(c, o + 0x80);
      for (int i = 0; i < n && i < 4; i++) {
        uint64_t e = arr ? nx_ld64(c, arr + 8ull * i) : 0;
        fprintf(stderr, "[jw] arr[%d]=%#llx vt=%#llx ev170=%#x state@-170..=%#llx\n", i,
                (unsigned long long)e, (unsigned long long)(e ? nx_ld64(c, e) : 0),
                (unsigned)(e && e + 0x174 <= nx_mem_size ? nx_ld32(c, e + 0x170) : 0),
                (unsigned long long)(e ? nx_ld64(c, e + 0x170 - 8) : 0));
      }
      g_jw_n = 0;
      for (int i = 0; i < n && i < 16; i++) {
        uint64_t e = arr ? nx_ld64(c, arr + 8ull * i) : 0;
        if (e) g_jw_ev[g_jw_n++] = e + 0x170;
      }
      fprintf(stderr, "[jw] recorded %d events\n", g_jw_n);
    }
  }
  { /* TEMP DEBUG: startup flow state snapshot, 1/s at the step machine entry. */
    static uint64_t last;
    if (pc == 0x1df2f80ull && nx_read_counter() - last > 19200000ull) {
      last = nx_read_counter();
      uint64_t sc = c->x[0];
      char nm[20] = {0}, sb[40] = {0};
      uint64_t step = 0;
      if (sc && sc + 0x730 <= nx_mem_size) step = nx_ld64(c, sc + 0x728);
      if (step && step + 20 <= nx_mem_size) {
        for (int i = 0; i < 19; i++) {
          uint8_t b = nx_ld8(c, step + i);
          if (!b) break;
          nm[i] = (b >= 0x20 && b < 0x7f) ? (char)b : '.';
        }
        for (int i = 0; i < 16; i++) snprintf(sb + 2 * i, 3, "%02x", nx_ld8(c, step + i));
      }
      fprintf(stderr, "[st] tid=%u%s state=%#x state2=%#x b330=%u b348=%u b370=%u step=\"%s\" "
                      "sb=%s o1=%#llx o1_280=%#x o2=%#llx a8=%#llx e0=%#llx\n",
              nx_host_tid(), nx_is_boot_thread() ? "M" : "",
              (unsigned)nx_ld32(c, 0x3c9f328ull),
              (unsigned)nx_ld32(c, 0x3c9f32cull),
              (unsigned)nx_ld8(c, 0x3c9f330ull),
              (unsigned)nx_ld8(c, 0x3c9f348ull),
              (unsigned)nx_ld8(c, 0x3c9f370ull), nm, sb,
              (unsigned long long)nx_ld64(c, 0x3ccfb50ull),
              (unsigned)nx_ld8(c, nx_ld64(c, 0x3ccfb50ull) + 0x280),
              (unsigned long long)nx_ld64(c, 0x3ca3e48ull),
              (unsigned long long)(sc ? nx_ld64(c, sc + 0x2a8) : 0),
              (unsigned long long)(sc ? nx_ld64(c, sc + 0x1e0) : 0));
    }
  }
  { /* TEMP DEBUG: job manager + per-job state, 1/s at the wait-all loop. */
    static uint64_t last;
    if (pc == 0x23a043cull && nx_read_counter() - last > 19200000ull) {
      last = nx_read_counter();
      uint64_t m = c->x[19];
      int n = 0;
      uint64_t arr = 0;
      if (m && m + 0xb8 <= nx_mem_size) {
        n = (int)(int32_t)nx_ld32(c, m + 0x78);
        arr = nx_ld64(c, m + 0x80);
      }
      fprintf(stderr, "[jm] tid=%u%s mgr=%#llx vt=%#llx n=%d arr=%#llx flag9c=%u flag98=%u "
                      "b0=%#llx n2=%d arr2=%#llx\n",
              nx_host_tid(), nx_is_boot_thread() ? "M" : "",
              (unsigned long long)m, (unsigned long long)(m ? nx_ld64(c, m) : 0), n,
              (unsigned long long)arr, (unsigned)(m ? nx_ld8(c, m + 0x9c) : 0),
              (unsigned)(m ? nx_ld32(c, m + 0x98) : 0),
              (unsigned long long)(m ? nx_ld64(c, m + 0xb0) : 0),
              (int)(m ? (int32_t)nx_ld32(c, m + 0x88) : 0),
              (unsigned long long)(m ? nx_ld64(c, m + 0x90) : 0));
      if (arr && n > 0 && n < 64)
        for (int i = 0; i < n && i < 6; i++) {
          uint64_t e = nx_ld64(c, arr + 8ull * (unsigned)i);
          if (!e || e + 0x178 > nx_mem_size) continue;
          fprintf(stderr, "[jm]  j%d=%#llx vt=%#llx id=%#x st4=%#x st100=%#x r0=%#x "
                          "rf8=%#x ev170=%#x ev38=%#x hnd=%#llx\n",
                  i, (unsigned long long)e, (unsigned long long)nx_ld64(c, e),
                  (unsigned)nx_ld32(c, e + 0xfc), (unsigned)nx_ld32(c, e + 0xd4),
                  (unsigned)nx_ld32(c, e + 0x100), (unsigned)nx_ld32(c, e + 0xd0),
                  (unsigned)nx_ld32(c, e + 0xf8), (unsigned)nx_ld32(c, e + 0x170),
                  (unsigned)nx_ld32(c, e + 0x38), (unsigned long long)nx_ld64(c, e + 0xe0));
        }
    }
  }
  { /* TEMP DEBUG: LightEvent signal/wait entry points: which events exist? */
    static uint64_t seen_w[24], seen_s[24];
    static unsigned nw, ns;
    if (pc == 0x4324ad0ull) {           /* SignalLightEventImpl(event) */
      uint64_t ev = c->x[0];
      int known = 0;
      for (unsigned i = 0; i < ns; i++) if (seen_s[i] == ev) { known = 1; break; }
      if (!known && ns < 24) {
        seen_s[ns++] = ev;
        fprintf(stderr, "[lev] signal0 ev=%#llx word=%#x mode=%u tid=%u lr=%#llx\n",
                (unsigned long long)ev,
                (unsigned)(ev + 4 <= nx_mem_size ? nx_ld32(c, ev) : 0),
                (unsigned)(ev + 5 <= nx_mem_size ? nx_ld8(c, ev + 4) : 0),
                nx_host_tid(), (unsigned long long)c->x[30]);
      }
    }
    if (pc == 0x4324c60ull || pc == 0x4324e30ull) {
      uint64_t ev = c->x[0];
      int known = 0;
      for (unsigned i = 0; i < nw; i++) if (seen_w[i] == ev) { known = 1; break; }
      if (!known && nw < 24) {
        seen_w[nw++] = ev;
        fprintf(stderr, "[lev] wait pc=%#llx ev=%#llx word=%#x mode=%u tid=%u lr=%#llx\n",
                (unsigned long long)pc, (unsigned long long)ev,
                (unsigned)(ev + 4 <= nx_mem_size ? nx_ld32(c, ev) : 0),
                (unsigned)(ev + 5 <= nx_mem_size ? nx_ld8(c, ev + 4) : 0),
                nx_host_tid(), (unsigned long long)c->x[30]);
      }
    }
  }
  uint64_t s = __atomic_add_fetch(&nx_steps, 1, __ATOMIC_RELAXED);
  if ((s & 0xFFFFFF) == 0)
    fprintf(stderr, "[tick] %llu steps pc=%#llx sp=%#llx\n",
            (unsigned long long)s, (unsigned long long)pc, (unsigned long long)c->sp);
  if (s > nx_step_limit) {
    fprintf(stderr, "[tick] instruction budget exhausted at pc=%#llx sp=%#llx x0=%#llx x1=%#llx\n",
            (unsigned long long)pc, (unsigned long long)c->sp,
            (unsigned long long)c->x[0], (unsigned long long)c->x[1]);
    nx_dump_threads();
    abort();
  }
}

__attribute__((weak)) void nx_svc(Ctx *c, uint32_t imm) {
  fprintf(stderr, "[nx] unimplemented SVC %#x at pc=%#llx x0=%#llx x1=%#llx x2=%#llx\n",
          imm, (unsigned long long)c->pc, (unsigned long long)c->x[0],
          (unsigned long long)c->x[1], (unsigned long long)c->x[2]);
  abort();
}

__attribute__((weak)) void nx_break(Ctx *c, uint32_t imm) {
  fprintf(stderr, "[nx] guest BRK #%u at pc=%#llx\n", imm, (unsigned long long)c->pc);
  abort();
}
