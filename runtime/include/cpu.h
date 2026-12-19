// NxWeb guest CPU state and memory interface.
// Guest VAs are identity-mapped into wasm linear memory for the compact layout;
// the alias region goes through a 4 KiB page table (see mem.c).
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define NX_MEM_BYTES 0x100000000ull  // 4 GiB wasm32 address space
#define NX_ALIAS_BASE 0xF0000000ull
#define NX_ALIAS_SIZE 0x10000000ull  // 256 MiB
#define NX_ALIAS_PAGES (NX_ALIAS_SIZE >> 12)
#define NX_PAGE_UNMAPPED 0xFFFFFFFFu

typedef union {
  uint8_t b[16];
  uint16_t h[8];
  uint32_t s[4];
  uint64_t d[2];
  float fs[4];
  double fd[2];
} V128;

typedef struct Ctx {
  uint64_t x[31];  // x0..x30; x31 is sp (or zr depending on context)
  uint64_t sp;
  uint64_t pc;
  uint64_t nzcv;  // bit3 N, bit2 Z, bit1 C, bit0 V
  uint64_t fpcr;
  uint32_t fpsr;
  uint64_t tpidr_el0;
  uint64_t tpidrro_el0;
  V128 v[32];
  void *thread;
  int nx_i;          /* emitter temporaries: constant locals per lifted function */
  int64_t nx_k;
  uint8_t nx_b0, nx_b1, nx_b2;
  uint64_t nx_next;  /* target for the tail-call dispatcher */
  uint64_t excl_addr, excl_val;
  int excl_size;
  V128 nx_t;
  double nx_fa, nx_fb;
} Ctx;

extern uint8_t *nx_mem;
extern uint64_t nx_mem_size;
extern uint32_t *nx_alias_map;  // page -> physical offset, or NX_PAGE_UNMAPPED

/* Optional write provenance: configured before boot, disabled by default.
   History is keyed by physical 8-byte cells, never by a transient list index.
   Store events are intents; span events sample completed host/atomic writes. */
extern volatile unsigned nx_write_trace_enabled;
int nx_write_trace_config(uint32_t physical_base, uint32_t bytes);
void nx_write_trace_store(Ctx *c, uint64_t va, unsigned size, uint64_t value);
void nx_write_trace_span(Ctx *c, uint64_t va, uint64_t physical, size_t bytes, unsigned kind);
void nx_write_trace_dump(uint64_t va, size_t bytes);

void nx_fault(uint64_t addr, size_t size, uint64_t pc, const char *what) __attribute__((noreturn));
void nx_unsupported(Ctx *c, uint64_t pc, uint32_t word, const char *what) __attribute__((noreturn));
void nx_dispatch(Ctx *c);
void nx_svc(Ctx *c, uint32_t imm);
void nx_break(Ctx *c, uint32_t imm);
uint64_t nx_read_counter(void);
void nx_tick(Ctx *c, uint64_t pc);
/* Host-thread identity for diagnostics: a small numeric id, and whether the
   caller is the guest's boot (main) thread. */
uint32_t nx_host_tid(void);
int nx_is_boot_thread(void);
/* Diagnostics: recent synchronization syscalls (waits/signals/threads). */
void nx_sync_rec(uint32_t imm, uint64_t a, uint64_t b, uint64_t c, uint64_t pc);
void nx_dump_sync_ring(void);
/* Diagnostics: snapshot every guest thread's pc/lr/sp. */
void nx_dump_threads(void);
void nx_dump_boot_ring(void);
extern uint64_t nx_steps, nx_step_limit;

// Allocate/zero the physical arena (native test harness; wasm uses its memory).
int nx_mem_init(size_t bytes);
void nx_mem_free(void);

static inline uint8_t nx_phys8(uint64_t a) {
  if (a >= nx_mem_size) nx_fault(a, 1, 0, "load8");
  return nx_mem[a];
}
static inline uint16_t nx_phys16(uint64_t a) {
  if (a > nx_mem_size - 2) nx_fault(a, 2, 0, "load16");
  uint16_t v; memcpy(&v, nx_mem + a, 2); return v;
}
static inline uint32_t nx_phys32(uint64_t a) {
  if (a > nx_mem_size - 4) nx_fault(a, 4, 0, "load32");
  uint32_t v; memcpy(&v, nx_mem + a, 4); return v;
}
static inline uint64_t nx_phys64(uint64_t a) {
  if (a > nx_mem_size - 8) nx_fault(a, 8, 0, "load64");
  uint64_t v; memcpy(&v, nx_mem + a, 8); return v;
}
static inline void nx_pst8(uint64_t a, uint8_t v) {
  if (a >= nx_mem_size) nx_fault(a, 1, 0, "store8");
  nx_mem[a] = v;
}
static inline void nx_pst16(uint64_t a, uint16_t v) {
  if (a > nx_mem_size - 2) nx_fault(a, 2, 0, "store16");
  memcpy(nx_mem + a, &v, 2);
}
static inline void nx_pst32(uint64_t a, uint32_t v) {
  if (a > nx_mem_size - 4) nx_fault(a, 4, 0, "store32");
  memcpy(nx_mem + a, &v, 4);
}
static inline void nx_pst64(uint64_t a, uint64_t v) {
  if (a > nx_mem_size - 8) nx_fault(a, 8, 0, "store64");
  memcpy(nx_mem + a, &v, 8);
}

// Resolve a guest address; alias-region pages are redirected to their physical page.
static inline uint64_t nx_g2p(uint64_t addr, size_t size, uint64_t pc) {
  // Pointer authentication (PAC) tags and the SDK's TLS heap tag live in the
  // high bits. The compact guest layout is entirely below 4 GiB, so any tagged
  // pointer whose low 32 bits fall inside the arena is folded back.
  if (addr > 0xFFFFFFFFull && (uint32_t)addr < nx_mem_size)
    addr = (uint32_t)addr;
  if (addr >= NX_ALIAS_BASE && addr < NX_ALIAS_BASE + NX_ALIAS_SIZE) {
    uint32_t phys = nx_alias_map[(addr - NX_ALIAS_BASE) >> 12];
    if (phys == NX_PAGE_UNMAPPED) nx_fault(addr, size, pc, "alias unmapped");
    uint64_t p = (uint64_t)phys + (addr & 0xFFF);
    if (p > nx_mem_size || size > nx_mem_size - p) nx_fault(addr, size, pc, "alias out of range");
    return p;
  }
  if (addr > nx_mem_size || size > nx_mem_size - addr) nx_fault(addr, size, pc, "guest out of range");
  return addr;
}

// Bring-up: the guest's null page (VA 0..0xFFF) is not backed on the console.
// Loads from it read as zero and stores are dropped, so a field read through a
// null object stays null instead of picking up unrelated bytes that could be
// mistaken for a vtable or a function pointer later.
#define NX_NULL_PAGE 0x1000ull
static inline int nx_on_null_page(uint64_t a, size_t sz) { return a < NX_NULL_PAGE; }
static inline void nx_null_page_touch(Ctx *c, uint64_t a, int wr) {
  static unsigned nl, ns;
  unsigned *n = wr ? &ns : &nl;
  if (*n < 12) {
    (*n)++;
    fprintf(stderr, "[np] %s a=%#llx pc=%#llx\n", wr ? "store" : "load",
            (unsigned long long)a, (unsigned long long)c->pc);
  }
}
static inline uint8_t nx_ld8(Ctx *c, uint64_t a) { if (nx_on_null_page(a, 1)) { nx_null_page_touch(c, a, 0); return 0; } if (a == 0xb3ea31a8ull) { static unsigned rd; if (rd++ < 24) fprintf(stderr, "[rd168] pc=%#llx lr=%#llx st=%u tid=%u\n", (unsigned long long)c->pc, (unsigned long long)c->x[30], (unsigned)(*(volatile uint32_t *)(nx_mem + 0x3c9f420ull)), nx_host_tid()); } uint8_t r = nx_phys8(nx_g2p(a, 1, c->pc)); { /* TEMP DEBUG: count hits of the 0x1df3420 first-run gate and its +0x2b flag. */
    extern unsigned long nx_gate_hits, nx_gate_2b0, nx_gate_2b1;
    if (c->pc == 0x1df3434ull) { nx_gate_hits++; if (r) nx_gate_2b1++; else nx_gate_2b0++; }
  } return r; }
static inline uint16_t nx_ld16(Ctx *c, uint64_t a) { if (nx_on_null_page(a, 2)) { nx_null_page_touch(c, a, 0); return 0; } return nx_phys16(nx_g2p(a, 2, c->pc)); }
static inline uint32_t nx_ld32(Ctx *c, uint64_t a) { if (nx_on_null_page(a, 4)) { nx_null_page_touch(c, a, 0); return 0; } return nx_phys32(nx_g2p(a, 4, c->pc)); }
static inline uint64_t nx_ld64(Ctx *c, uint64_t a) { if (nx_on_null_page(a, 8)) { nx_null_page_touch(c, a, 0); return 0; } uint64_t r = nx_phys64(nx_g2p(a, 8, c->pc)); { /* TEMP DEBUG: capture the latch object and scene at the 0x1df3420 gate. */
    extern uint64_t nx_gate_sm, nx_gate_scene, nx_gate_step;
    extern unsigned long nx_gate_n;
    if (c->pc == 0x1df3430ull) { nx_gate_sm = r; nx_gate_scene = c->x[19]; nx_gate_n++; }
    if (c->pc == 0x1df2fd4ull) nx_gate_step = c->x[19];
    /* TEMP DEBUG: record the descriptor at the exact external-list base load,
       not at dispatch entry where registers may refer to another descriptor. */
    if (c->pc == 0x24eeeb4ull) {
      extern void nx_note_desc(uint64_t, uint32_t);
      extern void nx_watch_list_add(uint64_t, uint32_t);
      uint64_t desc = a - 0x88ull;
      uint32_t count = (desc && desc + 0x84ull <= nx_mem_size) ? nx_ld32(c, desc + 0x80ull) : 0;
      nx_note_desc(desc, (uint32_t)nx_ld32(c, 0x3c9f420ull));
      nx_watch_list_add(r, count);
      { static unsigned arm; if (arm++ < 32)
          fprintf(stderr, "[dtable] desc=%#llx base=%#llx count=%u st=%u tid=%u\n",
                  (unsigned long long)desc, (unsigned long long)r, count,
                  (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid()); }
    }
    /* TEMP DEBUG: the element publisher loads [node+0x20] at 0x24e8da0.
       Sample the node identity and the published pointer, highlighting the
       bit0-tagged form that crashes the consumer. */
    if (c->pc == 0x24e8da0ull) {
      uint64_t node = c->x[22];
      uint64_t d12 = c->x[12];
      extern void nx_pub_note(uint64_t, uint32_t);
      extern void nx_watch_list_add(uint64_t, uint32_t);
      extern uint64_t nx_w_narr;
      /* x9 is the current record destination. The publisher increments
         [desc+0x80] before calculating it, so derive the list base from that
         post-increment count rather than the clobbered x10 register. */
      uint64_t record_dst = c->x[9];
      uint32_t published = (d12 && d12 + 0x84ull <= nx_mem_size) ? nx_ld32(c, d12 + 0x80ull) : 0;
      uint64_t array_base = (published && record_dst >= (uint64_t)(published - 1) * 0x18ull)
        ? record_dst - (uint64_t)(published - 1) * 0x18ull : 0;
      if (array_base) {
        nx_w_narr = array_base;
        nx_watch_list_add(array_base, published);
        static unsigned armn;
        if (armn++ < 32)
          fprintf(stderr, "[par] desc=%#llx record=%#llx base=%#llx pub=%u value=%#llx st=%u tid=%u\n",
                  (unsigned long long)d12, (unsigned long long)record_dst,
                  (unsigned long long)array_base, published, (unsigned long long)r,
                  (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
      }
      if (r & 1ull)
        fprintf(stderr, "[pub*] node=%#llx value=%#llx desc=%#llx base=%#llx count=%u st=%u pc=%#llx lr=%#llx tid=%u\n",
                (unsigned long long)node, (unsigned long long)r,
                (unsigned long long)d12, (unsigned long long)array_base, published,
                (unsigned)nx_ld32(c, 0x3c9f420ull),
                (unsigned long long)c->pc, (unsigned long long)c->x[30], nx_host_tid());
      nx_pub_note(d12, published);
      if (r & 1ull)
        fprintf(stderr, "[pub*] node=%#llx value=%#llx desc=%#llx base=%#llx count=%u st=%u pc=%#llx lr=%#llx tid=%u\n",
                (unsigned long long)node, (unsigned long long)r,
                (unsigned long long)d12, (unsigned long long)array_base, published,
                (unsigned)nx_ld32(c, 0x3c9f420ull),
                (unsigned long long)c->pc, (unsigned long long)c->x[30], nx_host_tid());
      nx_pub_note(d12, published);
    }
  } return r; }
static inline V128 nx_ld128(Ctx *c, uint64_t a) {
  V128 v;
  if (nx_on_null_page(a, 16)) { nx_null_page_touch(c, a, 0); memset(&v, 0, sizeof v); return v; }
  uint64_t p = nx_g2p(a, 16, c->pc);
  memcpy(&v, nx_mem + p, 16);
  return v;
}
static inline void nx_st8(Ctx *c, uint64_t a, uint8_t v);
static inline void nx_st16(Ctx *c, uint64_t a, uint16_t v);
static inline void nx_st32(Ctx *c, uint64_t a, uint32_t v);
static inline void nx_st64(Ctx *c, uint64_t a, uint64_t v);
/* Cross-part watch state: nx_watch_store is inline and instantiated in every
   part_*.c, so function-local statics would only observe stores emitted by the
   same part. Keep the state in main_wasm.c (one TU). */
extern uint64_t nx_w_tbg;
extern int nx_w_tgn;
extern int nx_w_stn;
extern uint64_t nx_w_stl[8];
/* Dynamic watch: base of the system object whose +0xc0..+0xff block gates the
   tile background processor ([0x3cc4a40]+0xd0). 0 = disabled. */
extern uint64_t nx_w_dyn;
extern int nx_w_dynn;
extern uint64_t nx_w_scene;
extern int nx_w_scenen;
extern uint64_t nx_w_wrap;
extern int nx_w_wrapn;
extern uint64_t nx_w_q;
extern int nx_w_qn;
extern uint64_t nx_w_lp, nx_w_d8;
extern int nx_w_lpn, nx_w_d8n;
/* TEMP DEBUG: title-scene calc-node array (see nx_watch_store). */
extern uint64_t nx_w_narr;
extern int nx_w_narrn;
extern int nx_w_g12n;
extern uint64_t nx_w_ev;
extern int nx_w_evn;
extern uint64_t nx_dlg_tgt, nx_dlg_this;
extern uint64_t nx_w_itm;
extern int nx_w_itmn;
extern uint64_t nx_w_gate;
extern int nx_w_gaten;
extern int nx_w_tgpn;
extern uint64_t nx_w_tgs;
extern int nx_w_tgsn;
extern int nx_w_fsn;
extern uint64_t nx_w_node, nx_w_node2;
extern int nx_w_noden, nx_w_node2n;
extern uint64_t nx_w_req;
extern int nx_w_rqn;
extern uint64_t nx_w_smobj;  /* scene readiness object passed to vt+0x10 */
/* TEMP DEBUG: watch the one-time flag byte [[0x3ce0e78]+0x419]. */
static inline void nx_watch_store(Ctx *c, uint64_t a, unsigned sz, uint64_t v) {
  /* Recording precedes the write and changes host diagnostic state only.
     Keep the ordinary path to one disabled flag check. */
  if (nx_write_trace_enabled) nx_write_trace_store(c, a, sz, v);
  static int n;
  static int ln;
  /* TEMP DEBUG: within the currently armed external element table, log only
     bit0-tagged pointer candidates. Ordinary valid [node+0x20] publications
     would otherwise exhaust the cap before the suspicious slot is written. */
  /* TEMP DEBUG: record addresses are guest heap VAs, not SDK stack VAs.
     Keep this filter in the observed table pages; the old 0x09... interval
     excluded every 0x9fae... table, even after the publisher armed it.
     Only pointer-field writes consume the quota, so flags in the remaining
     16 bytes of each record cannot exhaust it before a partial update. */
  if (a >= 0x9fae0000ull && a < 0x9faf0000ull) {
    extern int nx_watch_list_hit(uint64_t, unsigned, uint64_t *, uint32_t *);
    uint64_t wb=0; uint32_t wi=0;
    if (nx_watch_list_hit(a,sz,&wb,&wi) &&
        a - (wb + (uint64_t)wi * 0x18ull) < 8) {
      static unsigned lwr;
      if (lwr++ < 240)
        fprintf(stderr, "[lwrite] base=%#llx idx=%u a=%#llx off=%#llx sz=%u old=%#llx new=%#llx pc=%#llx lr=%#llx st=%u tid=%u\n",
                (unsigned long long)wb, wi, (unsigned long long)a,
                (unsigned long long)(a-(wb+(uint64_t)wi*0x18ull)), sz,
                (unsigned long long)nx_ld64(c,a&~7ull), (unsigned long long)v,
                (unsigned long long)c->pc, (unsigned long long)c->x[30],
                (unsigned)nx_ld32(c,0x3c9f420ull),nx_host_tid());
    }
  }
  /* TEMP DEBUG: exact descriptor-base write point. stp at 0x24e88a4 writes
     [descriptor+0x88] and the adjacent field before the flag/count settles;
     do not require flag/count to be initialized yet. */
  if ((c->pc == 0x24e88a4ull || c->pc == 0x24e88a0ull) && sz == 8 &&
      (uint32_t)v >= 0x9fae2e00u && (uint32_t)v < 0x9fae3900u) {
    static unsigned tba;
    if (tba++ < 240)
      fprintf(stderr, "[tbraw] a=%#llx v=%#llx pc=%#llx lr=%#llx st=%u tid=%u\n",
              (unsigned long long)a, (unsigned long long)v,
              (unsigned long long)c->pc, (unsigned long long)c->x[30],
              (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
  }
  /* TEMP DEBUG: descriptor table-base assignments. The corrupt element table
     lives near 0x9fae0000; watch stores of that guest-VA range into candidate
     descriptor+0x88 fields, then validate descriptor flags/count. */
  if (sz == 8 && (uint32_t)v >= 0x9fae2e00u && (uint32_t)v < 0x9fae3000u &&
      nx_ld32(c, 0x3c9f420ull) >= 11 && a >= 0x88ull && a <= nx_mem_size) {
    uint64_t d = a - 0x88ull;
    if (d >= 0x1000 && d + 0x9a <= nx_mem_size &&
        nx_ld8(c, d + 0x98ull) == 2 && nx_ld32(c, d + 0x80ull) <= 64) {
      static unsigned tp;
      if (tp++ < 500)
        fprintf(stderr, "[tbptr] desc=%#llx base=%#llx count=%u pc=%#llx lr=%#llx st=%u tid=%u\n",
                (unsigned long long)d, (unsigned long long)(uint32_t)v,
                (unsigned)nx_ld32(c, d + 0x80ull), (unsigned long long)c->pc,
                (unsigned long long)c->x[30], (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
  }
  /* TEMP DEBUG: log every-width writes in the guest stack page holding the
     external element table, but only during the late loader/title stages. */
  if (a >= 0x9fae2e00ull && a < 0x9fae3800ull && sz >= 1 && sz <= 8 &&
      nx_ld32(c, 0x3c9f420ull) >= 11) {
    static unsigned stack_slot;
    if (stack_slot++ < 1200) {
      uint64_t old = 0;
      if (a + sz <= nx_mem_size) {
        uint64_t p = nx_g2p(a, sz, c->pc);
        memcpy(&old, nx_mem + p, sz);
      }
      fprintf(stderr, "[stack-slot] a=%#llx sz=%u old=%#llx new=%#llx pc=%#llx lr=%#llx st=%u tid=%u\n",
              (unsigned long long)a, sz, (unsigned long long)old,
              (unsigned long long)v, (unsigned long long)c->pc,
              (unsigned long long)c->x[30],
              (unsigned)nx_ld32(c,0x3c9f420ull),nx_host_tid());
    }
  }
  /* TEMP DEBUG: exact bad element pointer in any guest region.  The corrupt
     24-byte record is on the guest stack (not the model heap), so heap-only
     probes cannot see its writer. */
  if ((sz == 8 || sz == 4) && v == 0xca674101ull && a < nx_mem_size && a + sz <= nx_mem_size) {
    static unsigned badrec;
    if (badrec++ < 80)
      fprintf(stderr, "[badwrite] va=%#llx phys=%#llx sz=%u v=%#llx pc=%#llx lr=%#llx st=%u tid=%u\n",
              (unsigned long long)a, (unsigned long long)nx_g2p(a, sz, c->pc), sz,
              (unsigned long long)v, (unsigned long long)c->pc, (unsigned long long)c->x[30],
              (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
  }
  if (nx_w_narr && a >= nx_w_narr && a + sz <= nx_w_narr + 0x400ull &&
      sz == 8 && (v & 7ull) == 1ull && nx_w_narrn < 200) {
    nx_w_narrn++;
    fprintf(stderr, "[narr*] a=%#llx off=%#llx sz=%u v=%#llx pc=%#llx lr=%#llx st=%u tid=%u\n",
            (unsigned long long)a, (unsigned long long)(a - nx_w_narr), sz,
            (unsigned long long)v, (unsigned long long)c->pc, (unsigned long long)c->x[30],
            (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
  }
  if (sz == 8 && (v & 1ull) && (v & ~7ull) >= 0x01000000ull && (v & ~7ull) < 0x100000000ull) {
    static unsigned oddp;
    if (oddp++ < 40)
      fprintf(stderr, "[oddp] a=%#llx v=%#llx pc=%#llx lr=%#llx st=%u tid=%u\n",
              (unsigned long long)a, (unsigned long long)v,
              (unsigned long long)c->pc, (unsigned long long)c->x[30],
              (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
  }
  /* TEMP DEBUG: bit0-tagged 32-bit pointers written into the model heap
     (0xb5a37830 + 0x14800000). Physical-address compare covers the alias
     window; a distance filter drops the allocator's self-relative free-list
     links (e.g. 0xca237ba9 stored at 0xca237ff8) so the interesting
     cross-heap publish is not crowded out by the hit cap. */
  if ((sz == 8 || sz == 4) && (v >> 32) == 0) {
    uint64_t vv = v & 0xffffffffull;
    if ((vv & 7ull) == 1ull && vv >= 0xca000000ull && vv < 0xcaa37830ull) {
      uint64_t p = nx_g2p(a, (size_t)sz, c->pc);
      if (p >= 0xb5a37830ull && p < 0xcaa37830ull &&
          (vv > p + 0x100000ull || p > vv + 0x100000ull)) {
        static unsigned mp;
        if (mp++ < 120)
          fprintf(stderr, "[mptr] a=%#llx phys=%#llx sz=%u v=%#llx pc=%#llx lr=%#llx st=%u tid=%u\n",
                  (unsigned long long)a, (unsigned long long)p, sz, (unsigned long long)v,
                  (unsigned long long)c->pc, (unsigned long long)c->x[30],
                  (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
      }
    }
  }
  /* A17: who stores the scene-start chain's function pointers?  The trigger
     lives in a runtime-constructed closure/heap object, so catch the store of
     the chain entrants themselves. */
  /* Title scene-readiness LightEvent gates queried by 0x2a2ab80. */
  if (sz == 1 && a >= 0x3c8b0a0ull && a <= 0x3c8b0d0ull) {
    static unsigned tg;
    if (tg++ < 80)
      fprintf(stderr, "[tg] off=%#llx v=%#llx pc=%#llx lr=%#llx st=%u tid=%u\n",
              (unsigned long long)(a - 0x3c8b000ull), (unsigned long long)(uint8_t)v,
              (unsigned long long)c->pc, (unsigned long long)c->x[30],
              (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
  }
  if (sz == 8) {
    static const uint64_t want[8] = {
      0x1e2c4f8ull, 0x1e2c544ull, 0x1e2ef3cull, 0x1e2ef48ull,
      0x1e33e18ull, 0x1e33e20ull, 0x1e4ca30ull, 0x1e4ca80ull,
    };
    for (int k = 0; k < 8; k++) {
      if (v != want[k]) continue;
      static unsigned wsv;
      if (wsv++ < 24)
        fprintf(stderr, "[wsv] v=%#llx a=%#llx pc=%#llx lr=%#llx st=%u tid=%u\n",
                (unsigned long long)v, (unsigned long long)a,
                (unsigned long long)c->pc, (unsigned long long)c->x[30],
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
      break;
    }
  }
  { /* TEMP DEBUG: lifecycle of the loader job completion event words. */
    static unsigned ev500, evc500;
    if ((a == 0x1496d500ull || a == 0x1496d504ull) && ev500++ < 300)
      fprintf(stderr, "[evd] 496 tid=%u pc=%#llx a=%#llx sz=%u v=%#llx\n",
              nx_host_tid(), (unsigned long long)c->pc, (unsigned long long)a, sz,
              (unsigned long long)v);
    if ((a == 0x1486c500ull || a == 0x1486c504ull) && evc500++ < 300)
      fprintf(stderr, "[evd] 486 tid=%u pc=%#llx a=%#llx sz=%u v=%#llx\n",
              nx_host_tid(), (unsigned long long)c->pc, (unsigned long long)a, sz,
              (unsigned long long)v);
  }
  { /* TEMP DEBUG: stores into the tile gate counter. */
    if (nx_w_gate && a >= nx_w_gate && a < nx_w_gate + 8ull && nx_w_gaten < 120) {
      nx_w_gaten++;
      fprintf(stderr, "[gat] tid=%u pc=%#llx a=%#llx sz=%u v=%#llx\n",
              nx_host_tid(), (unsigned long long)c->pc, (unsigned long long)a, sz,
              (unsigned long long)v);
    }
  }
  { /* TEMP DEBUG: stores into the loader work-request record. */
    if (nx_w_itm && a >= nx_w_itm && a < nx_w_itm + 0x80ull && nx_w_itmn < 200) {
      nx_w_itmn++;
      fprintf(stderr, "[itm] tid=%u pc=%#llx lr=%#llx a=%#llx sz=%u v=%#llx r0=%#llx r1=%#llx r2=%#llx sp=%#llx\n",
              nx_host_tid(), (unsigned long long)c->pc, (unsigned long long)c->x[30],
              (unsigned long long)a, sz, (unsigned long long)v,
              (unsigned long long)c->x[0], (unsigned long long)c->x[1],
              (unsigned long long)c->x[2], (unsigned long long)c->sp);
    }
  }
  { /* TEMP DEBUG: who sets the tile-background singleton pointer. */
    if (a == 0x3cc4a40ull && nx_w_tgpn < 20) {
      nx_w_tgpn++;
      fprintf(stderr, "[tgp] tid=%u pc=%#llx lr=%#llx sz=%u v=%#llx\n",
              nx_host_tid(), (unsigned long long)c->pc, (unsigned long long)c->x[30],
              sz, (unsigned long long)v);
    }
  }
  { /* TEMP DEBUG: stores around the tile gate field (+0xc0..+0xe0 of singleton). */
    if (nx_w_tgs && a + sz > nx_w_tgs && a < nx_w_tgs + 0x20ull && nx_w_tgsn < 80) {
      nx_w_tgsn++;
      fprintf(stderr, "[tgd] tid=%u pc=%#llx lr=%#llx a=%#llx sz=%u v=%#llx\n",
              nx_host_tid(), (unsigned long long)c->pc, (unsigned long long)c->x[30],
              (unsigned long long)a, sz, (unsigned long long)v);
    }
  }
  { /* TEMP DEBUG: flow state byte writes ([0x1131b520+0x200]). */
    if (a + sz > 0x1131b520ull + 0x200ull && a < 0x1131b520ull + 0x204ull && nx_w_fsn < 60) {
      nx_w_fsn++;
      fprintf(stderr, "[fs2] tid=%u pc=%#llx lr=%#llx a=%#llx sz=%u v=%#llx\n",
              nx_host_tid(), (unsigned long long)c->pc, (unsigned long long)c->x[30],
              (unsigned long long)a, sz, (unsigned long long)v);
    }
  }
  if (nx_w_smobj && a + sz > nx_w_smobj + 0x3a8ull && a < nx_w_smobj + 0x3a9ull) {
    static unsigned swr;
    if (swr++ < 32)
      fprintf(stderr, "[smw] obj=%#llx pc=%#llx lr=%#llx a=%#llx sz=%u v=%#llx st=%u tid=%u\n",
              (unsigned long long)nx_w_smobj, (unsigned long long)c->pc,
              (unsigned long long)c->x[30], (unsigned long long)a, sz,
              (unsigned long long)v, (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
  }
  { /* TEMP DEBUG: writes into the loader request Job (registry array[0]). */
    if (nx_w_req && a + sz > nx_w_req && a < nx_w_req + 0x80ull && nx_w_rqn < 200) {
      nx_w_rqn++;
      fprintf(stderr, "[rq] tid=%u pc=%#llx lr=%#llx a=%#llx off=%#llx sz=%u v=%#llx\n",
              nx_host_tid(), (unsigned long long)c->pc, (unsigned long long)c->x[30],
              (unsigned long long)a, (unsigned long long)(a - nx_w_req), sz,
              (unsigned long long)v);
    }
  }
  { /* TEMP DEBUG: writes into the loader command-list nodes. */
    if (nx_w_node && a + sz > nx_w_node && a < nx_w_node + 0x50ull && nx_w_noden < 160) {
      nx_w_noden++;
      fprintf(stderr, "[nd] tid=%u pc=%#llx lr=%#llx a=%#llx off=%#llx sz=%u v=%#llx\n",
              nx_host_tid(), (unsigned long long)c->pc, (unsigned long long)c->x[30],
              (unsigned long long)a, (unsigned long long)(a - nx_w_node), sz,
              (unsigned long long)v);
    }
    if (nx_w_node2 && a + sz > nx_w_node2 && a < nx_w_node2 + 0x50ull && nx_w_node2n < 160) {
      nx_w_node2n++;
      fprintf(stderr, "[nd2] tid=%u pc=%#llx lr=%#llx a=%#llx off=%#llx sz=%u v=%#llx\n",
              nx_host_tid(), (unsigned long long)c->pc, (unsigned long long)c->x[30],
              (unsigned long long)a, (unsigned long long)(a - nx_w_node2), sz,
              (unsigned long long)v);
    }
    /* The command-node constructor stores the class vptr (0x3bec478) at the
       node base; catch it even before the dynamic watch is armed. */
    if ((a == 0xaaba4cb8ull || a == 0xaaba53a0ull) && v == 0x3bec478ull) {
      static unsigned nv;
      if (nv++ < 20)
        fprintf(stderr, "[ndvt] tid=%u pc=%#llx lr=%#llx a=%#llx v=%#llx\n",
                nx_host_tid(), (unsigned long long)c->pc, (unsigned long long)c->x[30],
                (unsigned long long)a, (unsigned long long)v);
    }
  }
  if (a < 0x1000ull) {
    if (ln < 120) {
      ln++;
      fprintf(stderr, "[lw] pc=%#llx a=%#llx sz=%u v=%#llx\n",
              (unsigned long long)c->pc, (unsigned long long)a, sz,
              (unsigned long long)v);
    }
  }
  if (nx_w_ev && a >= nx_w_ev && a < nx_w_ev + 8ull && nx_w_evn < 120) {
    nx_w_evn++;
    fprintf(stderr, "[ev] tid=%u pc=%#llx a=%#llx sz=%u v=%#llx\n",
            nx_host_tid(), (unsigned long long)c->pc, (unsigned long long)a, sz,
            (unsigned long long)v);
  }
  if ((a == 0x3d1fd78ull || a == 0x3c9fd78ull) && nx_w_g12n < 60) {
    nx_w_g12n++;
    fprintf(stderr, "[g12] tid=%u pc=%#llx a=%#llx sz=%u v=%#llx\n",
            nx_host_tid(), (unsigned long long)c->pc, (unsigned long long)a, sz,
            (unsigned long long)v);
  }
  if (nx_w_lp && a >= nx_w_lp + 0x280ull && a < nx_w_lp + 0x2a0ull && nx_w_lpn < 200) {
    nx_w_lpn++;
    fprintf(stderr, "[lp] tid=%u pc=%#llx a=%#llx sz=%u v=%#llx\n",
            nx_host_tid(), (unsigned long long)c->pc, (unsigned long long)a, sz,
            (unsigned long long)v);
  }
  if (c->pc == 0x2c4aed8ull && sz == 4) {
    static unsigned wb;
    uint32_t st_ = *(volatile uint32_t *)(nx_mem + 0x3c9f420ull);
    if (st_ >= 3 && wb++ < 20)
      fprintf(stderr, "[wb] task=%#llx v=%#x st=%u tid=%u\n",
              (unsigned long long)(a - 0x40ull), (unsigned)(uint32_t)v, st_, nx_host_tid());
  }
  if (sz == 4 && (uint32_t)v == 3 && a >= 0xd4 && a + 8 <= nx_mem_size) {
    uint64_t base = a - 0xd4;
    uint64_t vt = *(uint64_t *)(nx_mem + base);
    if (vt >= 0x3b00000ull && vt < 0x3d66000ull) {
      static unsigned st3b;
      if (st3b++ < 40)
        fprintf(stderr, "[st3b] obj=%#llx vt=%#llx lr=%#llx st=%u tid=%u\n",
                (unsigned long long)base, (unsigned long long)vt,
                (unsigned long long)c->x[30],
                (unsigned)(*(volatile uint32_t *)(nx_mem + 0x3c9f420ull)), nx_host_tid());
    }
  }
  if (a >= 0xd4 && 0x3c9f328ull <= nx_mem_size) {
    uint64_t sc_ = *(uint64_t *)(nx_mem + 0x3c9f320ull);
    uint64_t d8_ = (sc_ && sc_ + 0x8d8ull <= nx_mem_size) ? *(uint64_t *)(nx_mem + sc_ + 0x8d0ull) : 0;
    uint64_t jb_ = (d8_ && d8_ + 0x30ull <= nx_mem_size) ? *(uint64_t *)(nx_mem + d8_ + 0x28ull) : 0;
    if (jb_ && a == jb_ + 0xd4ull) {
    static unsigned d4w;
    if (d4w++ < 40)
      fprintf(stderr, "[d4w] pc=%#llx lr=%#llx sz=%u v=%#llx st=%u tid=%u\n",
              (unsigned long long)c->pc, (unsigned long long)c->x[30], sz,
              (unsigned long long)v, (unsigned)(*(volatile uint32_t *)(nx_mem + 0x3c9f420ull)), nx_host_tid());
    }
  }
  if (a == 0x97821aa8ull) {
    static unsigned w168b;
    if (w168b++ < 40)
      fprintf(stderr, "[w168b] pc=%#llx lr=%#llx sz=%u v=%#llx st=%u tid=%u\n",
              (unsigned long long)c->pc, (unsigned long long)c->x[30], sz,
              (unsigned long long)v, (unsigned)(*(volatile uint32_t *)(nx_mem + 0x3c9f420ull)), nx_host_tid());
  }
  if (a >= 0x160 && a < 0x178) {
    uint64_t scv2 = (0x3c9f328ull <= nx_mem_size) ? *(uint64_t *)(nx_mem + 0x3c9f320ull) : 0;
    if (scv2 == 0xb3ea3040ull && a - 0x160 == scv2 + 0 && a >= scv2 + 0x160ull && a < scv2 + 0x178ull) {
      static unsigned q170;
      if (q170++ < 60)
        fprintf(stderr, "[q170] pc=%#llx lr=%#llx a=%#llx off=%#llx sz=%u v=%#llx st=%u tid=%u\n",
                (unsigned long long)c->pc, (unsigned long long)c->x[30],
                (unsigned long long)a, (unsigned long long)(a - scv2), sz,
                (unsigned long long)v, (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
  }
  if (a >= 0x168 && a < 0x170) {
    uint64_t scv = (0x3c9f328ull <= nx_mem_size) ? *(uint64_t *)(nx_mem + 0x3c9f320ull) : 0;
    if (scv && a - 0x168 == scv && a - 0x168 == 0xb3ea3040ull) {
      static unsigned s168;
      if (s168++ < 40)
        fprintf(stderr, "[s168] pc=%#llx lr=%#llx sz=%u v=%#llx st=%u tid=%u\n",
                (unsigned long long)c->pc, (unsigned long long)c->x[30], sz,
                (unsigned long long)v, (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
  }
  if (a >= 0x3ca3b28ull && a < 0x3ca3b88ull) {
    static unsigned pbw;
    if (pbw++ < 48)
      fprintf(stderr, "[pbw] pc=%#llx lr=%#llx a=%#llx sz=%u v=%#llx st=%u tid=%u\n",
              (unsigned long long)c->pc, (unsigned long long)c->x[30],
              (unsigned long long)a, sz, (unsigned long long)v,
              (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
  }
  if (sz == 8 && v == 0x1e479e0ull) {
    static unsigned dg;
    if (dg++ < 20)
      fprintf(stderr, "[dg] pc=%#llx lr=%#llx a=%#llx st=%u tid=%u\n",
              (unsigned long long)c->pc, (unsigned long long)c->x[30],
              (unsigned long long)a, (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
  }
  if (sz == 4 && c->pc == 0x2c4aed8ull) {
    static unsigned edw;
    if (edw++ < 40) {
      uint64_t b = a - 0x40;
      uint64_t dl = (b + 0x20 <= nx_mem_size) ? *(uint64_t *)(nx_mem + b + 0x10ull) : 0;
      uint64_t dv = (dl && dl + 8 <= nx_mem_size) ? *(uint64_t *)(nx_mem + dl) : 0;
      fprintf(stderr, "[edw] base=%#llx v=%#llx f10=%#llx dvt=%#llx st=%u tid=%u\n",
              (unsigned long long)b, (unsigned long long)(uint32_t)v,
              (unsigned long long)dl, (unsigned long long)dv,
              (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
  }
  if (sz == 4 && a >= 0x438) {
    uint64_t sc4 = (0x3c9f328ull <= nx_mem_size) ? *(uint64_t *)(nx_mem + 0x3c9f320ull) : 0;
    if (sc4 && a == sc4 + 0x438ull) {
      static unsigned s4w;
      if (s4w++ < 40)
        fprintf(stderr, "[s4w] pc=%#llx lr=%#llx v=%#llx st=%u tid=%u\n",
                (unsigned long long)c->pc, (unsigned long long)c->x[30],
                (unsigned long long)(uint32_t)v,
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
  }
  /* A17 guest side: the flow state-0 handler 0x1e07bf0 waits for
     [scene+0x2a8]; after the load the sequence object moves to +0x2a0 and
     +0x2a8 is cleared.  Log both writers to find the producer. */
  if (sz == 8 && a >= 0x2a0) {
    uint64_t sc2 = (0x3c9f328ull <= nx_mem_size) ? *(uint64_t *)(nx_mem + 0x3c9f320ull) : 0;
    if (sc2 && (a == sc2 + 0x2a0ull || a == sc2 + 0x2a8ull)) {
      static unsigned s2a;
      if (s2a++ < 40)
        fprintf(stderr, "[s2a] off=%#llx v=%#llx pc=%#llx lr=%#llx st=%u tid=%u\n",
                (unsigned long long)(a - sc2), (unsigned long long)v,
                (unsigned long long)c->pc, (unsigned long long)c->x[30],
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
  }
  if (sz == 4 && a >= 0xd0) {
    uint64_t tb = (0x3cc4a48ull <= nx_mem_size) ? *(uint64_t *)(nx_mem + 0x3cc4a40ull) : 0;
    if (tb && a == tb + 0xd0ull) {
      static unsigned tww;
      if (tww++ < 40)
        fprintf(stderr, "[tww] pc=%#llx lr=%#llx v=%#llx st=%u tid=%u\n",
                (unsigned long long)c->pc, (unsigned long long)c->x[30],
                (unsigned long long)(uint32_t)v,
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
  }
  /* Gate byte 0x3c9fd98 read by 0x1e10470 (fn_main_e10470).  Match any store
     that overlaps the byte, not just sz==1, so a wider stp/str covering it is
     not missed. */
  if (a <= 0x3c9fd98ull && a + sz > 0x3c9fd98ull) {
    static unsigned g98w;
    uint32_t st = nx_ld32(c, 0x3c9f420ull);
    if (g98w++ < 240)
      fprintf(stderr, "[g98w] gate_va=0x3c9fd98 a=%#llx sz=%u off=%#llx old=%#x new=%#llx pc=%#llx lr=%#llx st=%u tid=%u\n",
              (unsigned long long)a, sz, (unsigned long long)(0x3c9fd98ull - a),
              (unsigned)nx_ld8(c, 0x3c9fd98ull), (unsigned long long)v,
              (unsigned long long)c->pc, (unsigned long long)c->x[30], st, nx_host_tid());
  }
  if (sz == 4 && a >= 0x40 && a + 4 <= nx_mem_size) {
    /* Resolve the load task once per scene-manager identity change instead of
       dereferencing the manager chain on every 4-byte store. */
    static uint64_t d8_sc, d8_cache;
    uint64_t sc = (0x3c9f328ull <= nx_mem_size) ? *(uint64_t *)(nx_mem + 0x3c9f320ull) : 0;
    if (sc != d8_sc) {
      d8_sc = sc;
      d8_cache = (sc && sc + 0x8d8ull <= nx_mem_size) ? *(uint64_t *)(nx_mem + sc + 0x8d0ull) : 0;
    }
    uint64_t d8 = d8_cache;
    if (d8 && a == d8 + 0x40) {
      static unsigned d8w;
      uint32_t st = nx_ld32(c, 0x3c9f420ull);
      if (st >= 7 && d8w++ < 80)
        fprintf(stderr, "[d8w] task=%#llx old=%#x new=%#x pc=%#llx lr=%#llx st=%u tid=%u\n",
                (unsigned long long)d8, (unsigned)nx_ld32(c, a), (unsigned)(uint32_t)v,
                (unsigned long long)c->pc, (unsigned long long)c->x[30], st, nx_host_tid());
    }
  }
  if (nx_w_d8 && a >= nx_w_d8 && a < nx_w_d8 + 0x90ull && nx_w_d8n < 400) {
    nx_w_d8n++;
    fprintf(stderr, "[d8] tid=%u pc=%#llx lr=%#llx a=%#llx sz=%u v=%#llx dlg=%#llx dthis=%#llx\n",
            nx_host_tid(), (unsigned long long)c->pc, (unsigned long long)c->x[30],
            (unsigned long long)a, sz, (unsigned long long)v,
            (unsigned long long)nx_dlg_tgt, (unsigned long long)nx_dlg_this);
  }
  if (nx_w_q && a >= nx_w_q && a < nx_w_q + 0x120ull && nx_w_qn < 200) {
    nx_w_qn++;
    fprintf(stderr, "[qw2] tid=%u pc=%#llx a=%#llx sz=%u v=%#llx\n",
            nx_host_tid(), (unsigned long long)c->pc, (unsigned long long)a, sz,
            (unsigned long long)v);
  }
  if (nx_w_wrap && a >= nx_w_wrap && a < nx_w_wrap + 0x40ull && nx_w_wrapn < 120) {
    nx_w_wrapn++;
    fprintf(stderr, "[ww] tid=%u pc=%#llx a=%#llx sz=%u v=%#llx\n",
            nx_host_tid(), (unsigned long long)c->pc, (unsigned long long)a, sz,
            (unsigned long long)v);
  }
  if ((a == 0x3c9f420ull ||
       (nx_w_scene && a >= nx_w_scene + 0x180ull && a < nx_w_scene + 0x2c0ull)) &&
      nx_w_scenen < 260) {
    nx_w_scenen++;
    fprintf(stderr, "[sw] tid=%u pc=%#llx a=%#llx sz=%u v=%#llx\n",
            nx_host_tid(), (unsigned long long)c->pc, (unsigned long long)a, sz,
            (unsigned long long)v);
  }
  if (nx_w_dyn && a >= nx_w_dyn + 0xc0ull && a < nx_w_dyn + 0x100ull && nx_w_dynn < 200) {
    nx_w_dynn++;
    fprintf(stderr, "[dw] tid=%u pc=%#llx a=%#llx sz=%u v=%#llx\n",
            nx_host_tid(), (unsigned long long)c->pc, (unsigned long long)a, sz,
            (unsigned long long)v);
  }
  { /* TEMP DEBUG: writers of the layout job / message queue object. */
    static int qw;
    if ((a == 0xb6021098ull || a == 0xb60210a0ull) && qw < 80) {
      qw++;
      fprintf(stderr, "[qw] tid=%u pc=%#llx a=%#llx sz=%u v=%#llx lr=%#llx\n",
              nx_host_tid(), (unsigned long long)c->pc, (unsigned long long)a, sz,
              (unsigned long long)v, (unsigned long long)c->pc);
    }
  }
  { /* TEMP DEBUG: first-run latch writes on object [0x3ca49b8] = 0x100015c8
       (+0x28..+0x2f), and the two latch flag words touched by 0x1df343c. */
    static int fr;
    if (fr < 200 &&
        ((a >= 0x100015c8ull && a < 0x100015d0ull) ||
         (a >= 0x3ca3a70ull + 0x44b0ull && a < 0x3ca3a70ull + 0x44d0ull) ||
         (a >= 0x3ce0a98ull + 0x28ull && a < 0x3ce0a98ull + 0x30ull) ||
         (a >= 0x3ca5498ull && a < 0x3ca549cull))) {
      fr++;
      fprintf(stderr, "[fr] tid=%u pc=%#llx a=%#llx sz=%u v=%#llx lr=%#llx\n",
              nx_host_tid(), (unsigned long long)c->pc, (unsigned long long)a, sz,
              (unsigned long long)v, (unsigned long long)c->x[30]);
    }
  }
  { /* TEMP DEBUG: first word of the 48 static stage records (base 0x3cef048, stride 0x2f0). */
    static int rw;
    uint64_t roff = a - 0x3cef048ull;
    if (roff < 0x100ull * 0x2f0ull && (roff % 0x2f0ull) == 0 && rw < 300) {
      rw++;
      fprintf(stderr, "[rw] rec=%#llx idx=%llu v=%#llx sz=%u pc=%#llx tid=%u lr=%#llx cnt=%u\n",
              (unsigned long long)a, (unsigned long long)(roff / 0x2f0ull),
              (unsigned long long)v, sz,
              (unsigned long long)c->pc, nx_host_tid(), (unsigned long long)c->x[30],
              nx_ld32(c, 0x3d1e048ull));
    }
  }
  if (n >= 40) return;
  { /* TEMP DEBUG: who seeds the ASLR AddressSpaceAllocator at 0x4ca5b68? */
    static int an;
    if (a >= 0x4ca5b60ull && a < 0x4ca5b90ull && an < 32) {
      an++;
      fprintf(stderr, "[asw] pc=%#llx a=%#llx sz=%u v=%#llx\n",
              (unsigned long long)c->pc, (unsigned long long)a, sz,
              (unsigned long long)v);
    }
  }
  { /* TEMP DEBUG: track heap/global stores of the -8 poison pointer. */
    static int pn;
    if (v == 0xfffffffffffffff8ull && a >= 0xA000000ull && pn < 40) {
      pn++;
      fprintf(stderr, "[pn] pc=%#llx a=%#llx sz=%u v=%#llx\n",
              (unsigned long long)c->pc, (unsigned long long)a, sz, (unsigned long long)v);
    }
  }
  { /* TEMP DEBUG: who initializes the archive resource object p? */
    static int kn;
    if (a >= 0xb20768a0ull && a < 0xb20768c0ull && kn < 64) {
      kn++;
      fprintf(stderr, "[pw] pc=%#llx a=%#llx sz=%u v=%#llx\n",
              (unsigned long long)c->pc, (unsigned long long)a, sz, (unsigned long long)v);
    }
  }
  { /* TEMP DEBUG: resource interface wrapper 0x3250a438 and its +0x38. */
    static int wn;
    if (a >= 0x3250a438ull && a < 0x3250a500ull && wn < 64) {
      wn++;
      fprintf(stderr, "[ww] pc=%#llx a=%#llx sz=%u v=%#llx\n",
              (unsigned long long)c->pc, (unsigned long long)a, sz, (unsigned long long)v);
    }
  }
  { /* TEMP DEBUG: startup flow state machine (main 0x1df2f20) variables. */
    static int s0, s1, s2;
    if (a == 0x3c9f328ull && sz == 4 && s0 < 96) {
      s0++;
      fprintf(stderr, "[sw] state <- %#llx pc=%#llx tid=%u lr=%#llx\n",
              (unsigned long long)(v & 0xffffffffu), (unsigned long long)c->pc,
              nx_host_tid(), (unsigned long long)c->x[30]);
    }
    if ((a == 0x3c9f330ull || a == 0x3c9f370ull || a == 0x3c9f348ull) && sz == 1 && s1 < 96) {
      s1++;
      fprintf(stderr, "[sw] byte[%#llx] <- %#llx pc=%#llx tid=%u lr=%#llx\n",
              (unsigned long long)a, (unsigned long long)(v & 0xffu),
              (unsigned long long)c->pc, nx_host_tid(),
              (unsigned long long)c->x[30]);
    }
    if ((a == 0x3ccfb50ull || a == 0x3ca3e48ull) && s2 < 64) {
      s2++;
      fprintf(stderr, "[sw] ptr[%#llx] <- %#llx sz=%u pc=%#llx tid=%u\n",
              (unsigned long long)a, (unsigned long long)v, sz,
              (unsigned long long)c->pc, nx_host_tid());
    }
  }
  { /* TEMP DEBUG: sequence id / step-index globals, on value change. */
    static uint64_t lstep = ~0ull, lseq = ~0ull;
    static int sqn;
    extern uint64_t nx_app_scene;
    if (a == 0x3c9f328ull && sz == 4 && (v & 0xffffffffu) != lstep && sqn < 160) {
      sqn++;
      lstep = v & 0xffffffffu;
      fprintf(stderr, "[sq] step <- %#llx pc=%#llx tid=%u lr=%#llx\n",
              (unsigned long long)lstep, (unsigned long long)c->pc,
              nx_host_tid(), (unsigned long long)c->x[30]);
    }
    if (a == 0x3c9f32cull && sz == 4 && (v & 0xffffffffu) != lseq && sqn < 160) {
      sqn++;
      lseq = v & 0xffffffffu;
      fprintf(stderr, "[sq] seq  <- %#llx pc=%#llx tid=%u lr=%#llx\n",
              (unsigned long long)lseq, (unsigned long long)c->pc,
              nx_host_tid(), (unsigned long long)c->x[30]);
    }
    { /* TEMP DEBUG: applet scene-op state block 0x3c9f420..0x3c9f437. */
      /* State lives in main_wasm.c (one TU): every part_*.c instantiates this
         inline function, so function-local statics would only see stores
         emitted by their own part. */
      if (nx_w_stn < 220 && a >= 0x3c9f420ull && a < 0x3c9f438ull) {
        int k = (int)(a - 0x3c9f420ull);
        uint64_t nv = (sz == 1) ? (v & 0xff) : (sz == 4) ? (v & 0xffffffffu) : v;
        if (k < 8 && nv != nx_w_stl[k]) {
          nx_w_stn++; nx_w_stl[k] = nv;
          fprintf(stderr, "[st8] %#llx <- %#llx sz=%u pc=%#llx tid=%u lr=%#llx\n",
                  (unsigned long long)a, (unsigned long long)nv, sz,
                  (unsigned long long)c->pc, nx_host_tid(), (unsigned long long)c->x[30]);
        }
      }
    }
    { /* TEMP DEBUG: title-background object handle and its +0x40 state word. */
      extern uint64_t nx_app_scene;
      if (nx_app_scene && a == nx_app_scene + 0x8d0ull && nx_w_tgn < 40) {
        nx_w_tgn++;
        fprintf(stderr, "[tg] scene+0x8d0 <- %#llx pc=%#llx tid=%u lr=%#llx j20=%#llx j28=%#llx j40=%#x j44=%#x j58=%#x vt=%#llx\n",
                (unsigned long long)v, (unsigned long long)c->pc, nx_host_tid(),
                (unsigned long long)c->x[30],
                (unsigned long long)(v && v + 0x28 < nx_mem_size ? nx_ld64(c, v + 0x20) : 0ull),
                (unsigned long long)(v && v + 0x30 < nx_mem_size ? nx_ld64(c, v + 0x28) : 0ull),
                (unsigned)(v && v + 0x44 < nx_mem_size ? nx_ld32(c, v + 0x40) : 0xffffffffu),
                (unsigned)(v && v + 0x48 < nx_mem_size ? nx_ld32(c, v + 0x44) : 0xffffffffu),
                (unsigned)(v && v + 0x5c < nx_mem_size ? nx_ld32(c, v + 0x58) : 0xffffffffu),
                (unsigned long long)(v && v + 8 < nx_mem_size ? nx_ld64(c, v) : 0ull));
        nx_w_tbg = v;
      }
      if (nx_w_tbg && nx_w_tgn < 80) {
        /* Match on *physical* addresses: the phase write can arrive through a
           virtual-pool alias (NX_ALIAS_BASE), which an identity VA compare
           misses. The alias test is a single compare on the hot path. */
        int hit = (a == nx_w_tbg + 0x40ull);
        uint64_t aphys = 0;
        if (!hit && a >= NX_ALIAS_BASE && a < NX_ALIAS_BASE + NX_ALIAS_SIZE) {
          aphys = nx_g2p(a, sz, c->pc);
          hit = (aphys == nx_g2p(nx_w_tbg + 0x40ull, 4, c->pc));
        }
        if (hit) {
          nx_w_tgn++;
          fprintf(stderr, "[tg] tbg+0x40 <- %#llx sz=%u raw=%#llx phys=%#llx pc=%#llx tid=%u lr=%#llx\n",
                  (unsigned long long)v, sz, (unsigned long long)a,
                  (unsigned long long)(aphys ? aphys : nx_g2p(a, sz, c->pc)),
                  (unsigned long long)c->pc, nx_host_tid(),
                  (unsigned long long)c->x[30]);
        }
      }
    }
    } /* end [sq] block */
    { /* TEMP DEBUG: mark execution of the first-run latch path (stores at known pcs). */
      extern unsigned long nx_gate_in, nx_latch1, nx_latch2;
      extern uint64_t nx_l1a, nx_l2a;
      if (c->pc == 0x1df3428ull) nx_gate_in++;
      else if (c->pc == 0x1df3448ull) { nx_latch1++; nx_l1a = a; }
      else if (c->pc == 0x1df3790ull) { nx_latch2++; nx_l2a = a - 0x28ull; }
    }
    { /* TEMP DEBUG: first-run latch writes (save-check object, flags, title bits). */
      static int tm;
      static uint64_t lt[8];
      const uint64_t ta[8] = { 0x3ca5498ull, 0x100015f1ull, 0x100015f3ull, 0x3cae3f8ull,
                               0x3cae430ull, 0x3ce0ac0ull, 0x3ce2388ull, 0x100015f0ull };
      if (tm < 160) {
        for (int i = 0; i < 8; i++) {
          if (a == ta[i] && v != lt[i]) {
            tm++; lt[i] = v;
            fprintf(stderr, "[tm] %#llx <- %#llx sz=%u pc=%#llx tid=%u lr=%#llx\n",
                    (unsigned long long)a, (unsigned long long)v, sz,
                    (unsigned long long)c->pc, nx_host_tid(),
                    (unsigned long long)c->x[30]);
            break;
          }
        }
      }
    }
    { /* TEMP DEBUG: who fills the GameScene step slots +0x2a0/+0x2a8. */
      extern uint64_t nx_app_scene;
      static int apn;
      if (nx_app_scene && apn < 48 &&
          (a == nx_app_scene + 0x2a0ull || a == nx_app_scene + 0x2a8ull ||
           a == nx_app_scene + 0x1e0ull || a == nx_app_scene + 0x1d0ull)) {
        apn++;
        fprintf(stderr, "[apw] a=%#llx off=%#llx v=%#llx sz=%u pc=%#llx tid=%u lr=%#llx\n",
                (unsigned long long)a, (unsigned long long)(a - nx_app_scene),
                (unsigned long long)v, sz, (unsigned long long)c->pc,
                nx_host_tid(), (unsigned long long)c->x[30]);
      }
    }
  { /* TEMP DEBUG: sdk descriptor 0xa9b7c000 used by the serialization loop. */
    static int an2;
    if (a >= 0xa9b7c000ull && a < 0xa9b7c100ull && an2 < 96) {
      an2++;
      fprintf(stderr, "[aw] pc=%#llx a=%#llx sz=%u v=%#llx\n",
              (unsigned long long)c->pc, (unsigned long long)a, sz, (unsigned long long)v);
    }
  }
  { /* TEMP DEBUG: who writes the SLink2DB decompression buffer? */
    static int dz;
    if (a >= 0xa93b17a0ull && a < 0xa93b27a0ull && dz < 64) {
      dz++;
      fprintf(stderr, "[dz] pc=%#llx a=%#llx sz=%u v=%#llx\n",
              (unsigned long long)c->pc, (unsigned long long)a, sz, (unsigned long long)v);
    }
  }
  { /* TEMP DEBUG: track writers of two mid-buffer regions (decompressor vs overwrite). */
    static int dx;
    int in1 = a >= 0xa93b57a0ull && a < 0xa93b57c0ull;   /* buffer+0x4000 */
    int in2 = a >= 0xa93b97a0ull && a < 0xa93b97c0ull;   /* buffer+0x8000 */
    if ((in1 || in2) && dx < 96) {
      dx++;
      fprintf(stderr, "[dx] pc=%#llx a=%#llx sz=%u v=%#llx\n",
              (unsigned long long)c->pc, (unsigned long long)a, sz, (unsigned long long)v);
    }
  }
  { /* TEMP DEBUG: first output bytes after the initial 0x100 match. */
    static int dw;
    if (a >= 0xa93b18a0ull && a < 0xa93b1ca0ull && dw < 400) {
      dw++;
      fprintf(stderr, "[dw] pc=%#llx a=%#llx sz=%u v=%#llx\n",
              (unsigned long long)c->pc, (unsigned long long)a, sz, (unsigned long long)v);
    }
  }
  { /* TEMP DEBUG: every writer covering the bytes at buffer+0x100/+0x101. */
    static int dv;
    if (a <= 0xa93b18a0ull && a + sz > 0xa93b18a0ull && dv < 64) {
      dv++;
      fprintf(stderr, "[dv] pc=%#llx a=%#llx sz=%u v=%#llx tls=%#llx\n",
              (unsigned long long)c->pc, (unsigned long long)a, sz,
              (unsigned long long)v, (unsigned long long)c->tpidrro_el0);
    }
  }
  if (a >= 0x3ce0e78ull && a < 0x3ce0e80ull) {
    n++;
    fprintf(stderr, "[pl] pc=%#llx a=%#llx sz=%u v=%#llx\n",
            (unsigned long long)c->pc, (unsigned long long)a, sz,
            (unsigned long long)v);
  } else if (a >= 0x10001100ull && a < 0x10001200ull) {
    n++;
    fprintf(stderr, "[fl] pc=%#llx a=%#llx sz=%u v=%#llx\n",
            (unsigned long long)c->pc, (unsigned long long)a, sz,
            (unsigned long long)v);
  } else if (a >= 0x32509690ull && a < 0x325096b0ull) {
    n++;
    fprintf(stderr, "[sm] pc=%#llx a=%#llx sz=%u v=%#llx\n",
            (unsigned long long)c->pc, (unsigned long long)a, sz,
            (unsigned long long)v);
  } else if (a >= 0x97821960ull && a < 0x97821980ull) {
    static int hn;
    if (hn < 64) {
      hn++;
      fprintf(stderr, "[hw] pc=%#llx a=%#llx sz=%u v=%#llx\n",
              (unsigned long long)c->pc, (unsigned long long)a, sz,
              (unsigned long long)v);
    }
  } else if (a >= 0x3250a438ull && a < 0x3250a480ull) {
    static int in;
    if (in < 64) {
      in++;
      fprintf(stderr, "[iw] pc=%#llx a=%#llx sz=%u v=%#llx\n",
              (unsigned long long)c->pc, (unsigned long long)a, sz,
              (unsigned long long)v);
    }
  }
}
/* TEMP DEBUG: return the record index containing the intermittent bad pointer
   in an external element list, or UINT32_MAX. Bound the scan to 64 records. */
static inline uint32_t nx_probe_bad_external_list(Ctx *c, uint64_t desc) {
  if (!desc || desc + 0x90ull > nx_mem_size) return UINT32_MAX;
  uint32_t count = nx_ld32(c, desc + 0x80ull);
  uint64_t base = nx_ld64(c, desc + 0x88ull);
  if (!base || count > 64 || base + (uint64_t)count * 0x18ull > nx_mem_size)
    return UINT32_MAX;
  for (uint32_t i = 0; i < count; i++)
    if (nx_ld64(c, base + (uint64_t)i * 0x18ull) == 0xca674101ull) return i;
  return UINT32_MAX;
}
static inline void nx_st8(Ctx *c, uint64_t a, uint8_t v) { nx_watch_store(c, a, 1, v); if (nx_on_null_page(a, 1)) { nx_null_page_touch(c, a, 1); return; } nx_pst8(nx_g2p(a, 1, c->pc), v); }
static inline void nx_st16(Ctx *c, uint64_t a, uint16_t v) { nx_watch_store(c, a, 2, v); if (nx_on_null_page(a, 2)) { nx_null_page_touch(c, a, 1); return; } nx_pst16(nx_g2p(a, 2, c->pc), v); }
static inline void nx_st32(Ctx *c, uint64_t a, uint32_t v) { nx_watch_store(c, a, 4, v); if (nx_on_null_page(a, 4)) { nx_null_page_touch(c, a, 1); return; } nx_pst32(nx_g2p(a, 4, c->pc), v); }
static inline void nx_st64(Ctx *c, uint64_t a, uint64_t v) { nx_watch_store(c, a, 8, v); if (nx_on_null_page(a, 8)) { nx_null_page_touch(c, a, 1); return; } nx_pst64(nx_g2p(a, 8, c->pc), v); }
static inline void nx_st128(Ctx *c, uint64_t a, V128 v) {
  /* TEMP DEBUG: 16-byte stores bypassed nx_watch_store entirely, hiding the
     tagged pointer write we are chasing. Feed both halves to the watch hook
     (observational only; the actual store below is unchanged). */
  { uint64_t lo, hi; memcpy(&lo, &v, 8); memcpy(&hi, (const char *)&v + 8, 8);
    nx_watch_store(c, a, 8, lo); nx_watch_store(c, a + 8, 8, hi); }
  if (nx_on_null_page(a, 16)) { nx_null_page_touch(c, a, 1); return; }
  uint64_t p = nx_g2p(a, 16, c->pc);
  memcpy(nx_mem + p, &v, 16);
}
static inline uint8_t *nx_g2h(Ctx *c, uint64_t a, size_t n) { return nx_mem + nx_g2p(a, n, c->pc); }

static inline void nx_alias_bind(uint64_t va, uint64_t phys_off, size_t bytes) {
  uint64_t page = (va - NX_ALIAS_BASE) >> 12;
  size_t pages = (bytes + 0xFFF) >> 12;
  for (size_t i = 0; i < pages; i++) nx_alias_map[page + i] = (uint32_t)(phys_off + (i << 12));
}
static inline void nx_alias_unbind(uint64_t va, size_t bytes) {
  uint64_t page = (va - NX_ALIAS_BASE) >> 12;
  size_t pages = (bytes + 0xFFF) >> 12;
  for (size_t i = 0; i < pages; i++) nx_alias_map[page + i] = NX_PAGE_UNMAPPED;
}
