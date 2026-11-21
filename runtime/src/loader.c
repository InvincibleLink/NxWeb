#include "cpu.h"
#include "loader.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#define TAB_MAGIC "TOTKTAB1"
#define TAB_VERSION "botw160"
#define ENTRY_SYMBOL "_ZN2nn4init5StartEmmPFvvES2_"

typedef struct { char magic[8], version[8]; uint32_t nmodule, format;
  uint64_t probe_plt, probe_slot, strings, strings_size, size; } TabHeader;
typedef struct { char name[16], digest[72];
  uint64_t file_size, text_end, ro_off, data_off, patch_off, key_off, init, ctor_flag,
           init_array, init_size, symbols, relocs, gates;
  uint32_t nsym, nreloc, ngate, reserved; } TabModule;
typedef struct { uint64_t value, size; uint32_t name; uint8_t defined, binding, type, reserved; } TabSymbol;
typedef struct { uint64_t where; uint32_t kind, symbol; int64_t addend; } TabReloc;

_Static_assert(sizeof(TabHeader) == 64, "header");
_Static_assert(sizeof(TabModule) == 208, "module");
_Static_assert(sizeof(TabSymbol) == 24, "symbol");
_Static_assert(sizeof(TabReloc) == 24, "reloc");

#define HASH_SIZE 131072
#define NAME_MAX 256

typedef struct { const char *name; int module; uint64_t value; } SymEnt;

static SymEnt g_syms[HASH_SIZE];
static uint32_t g_stub_next;
typedef struct { char name[NAME_MAX]; uint64_t addr; } StubEnt;
static StubEnt g_stubs[512];
static uint32_t g_stub_count;

const char *nx_loader_stub_name(uint64_t addr) {
  for (uint32_t i = 0; i < g_stub_count; i++)
    if (g_stubs[i].addr == addr) return g_stubs[i].name;
  return "";
}

NxLoader nx_loader;

static uint64_t hash_name(const char *s) {
  uint64_t h = 1469598103934665603ull;
  while (*s) { h ^= (unsigned char)*s++; h *= 1099511628211ull; }
  return h;
}

static SymEnt *hash_get(const char *name) {
  uint64_t h = hash_name(name) & (HASH_SIZE - 1);
  for (uint32_t i = 0; i < HASH_SIZE; i++) {
    SymEnt *e = &g_syms[(h + i) & (HASH_SIZE - 1)];
    if (!e->name) return e;
    if (!strcmp(e->name, name)) return e;
  }
  return NULL;
}

static void hash_put(const char *name, int module, uint64_t value) {
  SymEnt *e = hash_get(name);
  if (e && !e->name) { e->name = name; e->module = module; e->value = value; }
}

static uint64_t stub_for(const char *name) {
  for (uint32_t i = 0; i < g_stub_count; i++)
    if (!strcmp(g_stubs[i].name, name)) return g_stubs[i].addr;
  if (g_stub_count < 512) {
    size_t n = strlen(name);
    if (n >= NAME_MAX) n = NAME_MAX - 1;
    memcpy(g_stubs[g_stub_count].name, name, n);
    g_stubs[g_stub_count].name[n] = 0;
    g_stubs[g_stub_count].addr = NX_STUB_BASE + (uint64_t)g_stub_next++ * NX_STUB_STRIDE;
    return g_stubs[g_stub_count++].addr;
  }
  return 0;
}

static int read_file(const char *path, void **out, size_t *size) {
  int fd = open(path, O_RDONLY);
  if (fd < 0) { fprintf(stderr, "[loader] open %s: %s\n", path, strerror(errno)); return -1; }
  struct stat st;
  if (fstat(fd, &st) != 0 || st.st_size <= 0) { close(fd); return -1; }
  void *p = malloc((size_t)st.st_size);
  if (!p) { close(fd); return -1; }
  size_t got = 0;
  while (got < (size_t)st.st_size) {
    ssize_t n = read(fd, (char *)p + got, (size_t)st.st_size - got);
    if (n <= 0) break;
    got += (size_t)n;
  }
  close(fd);
  if (got != (size_t)st.st_size) { free(p); return -1; }
  *out = p; *size = got;
  return 0;
}

static const char *tab_string(const uint8_t *tab, uint64_t strings, uint64_t size, uint32_t off) {
  if (off >= size) return "";
  return (const char *)(tab + strings + off);
}

int nx_loader_init(const char *data_dir) {
  static const char *names[] = {"main", "sdk", "subsdk0"};
  static const uint64_t bases[] = {0x01000000ull, 0x04000000ull, 0x05000000ull};
  char path[1024];
  void *tab_data = NULL;
  size_t tab_size = 0;
  snprintf(path, sizeof path, "%s/native-reference/build-game-data-botw160/runtime-tables.bin", data_dir);
  if (read_file(path, &tab_data, &tab_size) != 0) return -1;
  const uint8_t *tab = tab_data;
  const TabHeader *h = (const TabHeader *)tab;
  if (memcmp(h->magic, TAB_MAGIC, 8) || memcmp(h->version, TAB_VERSION, 8) ||
      h->format != 1 || h->size != tab_size || h->nmodule < 1 || h->nmodule > NX_MAX_MODULES)
    return -2;

  memset(&nx_loader, 0, sizeof nx_loader);
  nx_loader.modules = h->nmodule;
  const TabModule *tm = (const TabModule *)(tab + sizeof *h);

  // 1. map the raw images.
  for (uint32_t i = 0; i < h->nmodule; i++) {
    NxModule *m = &nx_loader.mod[i];
    snprintf(m->name, sizeof m->name, "%s", tm[i].name);
    m->base = 0;
    for (size_t k = 0; k < sizeof(names) / sizeof(names[0]); k++)
      if (!strcmp(tm[i].name, names[k])) m->base = bases[k];
    if (!m->base) return -3;
    m->file_size = tm[i].file_size;
    m->text_end = tm[i].text_end;
    m->ro_off = tm[i].ro_off; m->data_off = tm[i].data_off;
    m->patch_off = tm[i].patch_off; m->key_off = tm[i].key_off;
    m->init_array = tm[i].init_array; m->init_size = tm[i].init_size;
    m->nsym = tm[i].nsym; m->nreloc = tm[i].nreloc;
    void *img = NULL; size_t sz = 0;
    snprintf(path, sizeof path, "%s/raw/%s.img", data_dir, m->name);
    if (read_file(path, &img, &sz) != 0) return -4;
    // The NSO image covers the code/data; the tables' file_size also counts the
    // rewriter's key page and patch area, which are zero/absent in our raw image.
    if (sz > m->file_size) { free(img); return -5; }
    if (m->base + m->file_size > nx_mem_size) { free(img); return -6; }
    memcpy(nx_mem + m->base, img, sz);
    memset(nx_mem + m->base + sz, 0, m->file_size - sz);
    m->size = m->file_size;
    free(img);
  }

  // 2. global defined-symbol hash.
  memset(g_syms, 0, sizeof g_syms);
  for (uint32_t i = 0; i < h->nmodule; i++) {
    const TabModule *t = &tm[i];
    const TabSymbol *sym = (const TabSymbol *)(tab + t->symbols);
    for (uint32_t k = 0; k < t->nsym; k++) {
      if (!sym[k].defined) continue;
      const char *name = tab_string(tab, h->strings, h->strings_size, sym[k].name);
      hash_put(name, (int)i, sym[k].value);
    }
  }

  // 3. relocations.
  for (uint32_t i = 0; i < h->nmodule; i++) {
    NxModule *m = &nx_loader.mod[i];
    const TabModule *t = &tm[i];
    const TabSymbol *sym = (const TabSymbol *)(tab + t->symbols);
    const TabReloc *rel = (const TabReloc *)(tab + t->relocs);
    for (uint32_t k = 0; k < t->nreloc; k++) {
      uint64_t where = m->base + rel[k].where;
      uint64_t v;
      if (rel[k].kind == 1027) {
        v = m->base + (uint64_t)rel[k].addend;
        nx_loader.relocated++;
      } else {
        if (rel[k].symbol >= t->nsym) return -7;
        const char *name = tab_string(tab, h->strings, h->strings_size, sym[rel[k].symbol].name);
        if (sym[rel[k].symbol].defined) {
          v = m->base + sym[rel[k].symbol].value;
          nx_loader.relocated++; m->reloc_ok++;
        } else {
          SymEnt *e = hash_get(name);
          if (e && e->name) {
            v = nx_loader.mod[e->module].base + e->value;
            nx_loader.cross++; m->reloc_cross++; nx_loader.relocated++;
          } else {
            v = stub_for(name);
            nx_loader.unresolved++; m->reloc_unresolved++;
            if (nx_loader.unresolved <= 64)
              fprintf(stderr, "[loader] unresolved import %s -> stub %#llx\n", name, (unsigned long long)v);
          }
        }
        if (rel[k].kind != 1026) v += (uint64_t)rel[k].addend;
      }
      if (where + 8 > nx_mem_size) return -8;
      memcpy(nx_mem + where, &v, 8);
    }
  }

  // 4. entry point.
  for (uint32_t i = 0; i < h->nmodule; i++) {
    const TabModule *t = &tm[i];
    const TabSymbol *sym = (const TabSymbol *)(tab + t->symbols);
    for (uint32_t k = 0; k < t->nsym; k++) {
      const char *name = tab_string(tab, h->strings, h->strings_size, sym[k].name);
      if (!strcmp(name, ENTRY_SYMBOL)) {
        snprintf(nx_loader.entry_symbol, sizeof nx_loader.entry_symbol, "%s", name);
        nx_loader.entry_address = nx_loader.mod[i].base + sym[k].value;
        nx_loader.mod[i].entry = nx_loader.entry_address;
      }
    }
  }
  free(tab_data);
  return nx_loader.entry_address ? 0 : -9;
}

uint64_t nx_module_base(const char *name) {
  for (uint32_t i = 0; i < nx_loader.modules; i++)
    if (!strcmp(nx_loader.mod[i].name, name)) return nx_loader.mod[i].base;
  return 0;
}

static int g_inited[NX_MAX_MODULES];

void nx_run_init_arrays_named(void *ctxp, const char *name) {
  Ctx *c = ctxp;
  for (uint32_t i = 0; i < nx_loader.modules; i++) {
    NxModule *m = &nx_loader.mod[i];
    if (strcmp(m->name, name)) continue;
    if (g_inited[i]) return;
    g_inited[i] = 1;
    if (!m->init_array || !m->init_size) return;
    uint64_t addr = m->base + m->init_array;
    fprintf(stderr, "[init] %s: %llu entries at %#llx\n", m->name,
            (unsigned long long)(m->init_size / 8), (unsigned long long)addr);
    unsigned n = 0;
    for (uint64_t off = 0; off + 8 <= m->init_size; off += 8) {
      uint64_t fn = 0;
      if (addr + off + 8 > nx_mem_size) break;
      memcpy(&fn, nx_mem + addr + off, 8);
      if (fn) { if (n++ < 5) fprintf(stderr, "[init] %s[%u] -> %#llx\n", m->name, (unsigned)(off/8), (unsigned long long)fn); c->nx_next = fn; nx_dispatch(c); }
    }
    return;
  }
}

void nx_run_init_arrays(void *ctxp) {
  nx_run_init_arrays_named(ctxp, "sdk");
  nx_run_init_arrays_named(ctxp, "subsdk0");
  nx_run_init_arrays_named(ctxp, "main");
}

void nx_run_fini_arrays(void *ctxp) {
  Ctx *c = ctxp;
  for (int i = (int)nx_loader.modules - 1; i >= 0; i--) {
    NxModule *m = &nx_loader.mod[i];
    if (!m->init_array || !m->init_size) continue;
    uint64_t addr = m->base + m->init_array;
    for (int64_t off = (int64_t)m->init_size - 8; off >= 0; off -= 8) {
      uint64_t fn = 0;
      memcpy(&fn, nx_mem + addr + (uint64_t)off, 8);
      if (fn) { c->nx_next = fn; nx_dispatch(c); }
    }
  }
}

uint64_t nx_symbol_addr(const char *symbol) {
  SymEnt *e = hash_get(symbol);
  return (e && e->name) ? nx_loader.mod[e->module].base + e->value : 0;
}

void nx_loader_report(void) {
  fprintf(stderr, "[loader] entry %s at %#llx; relocated %llu (cross %llu), unresolved %llu\n",
          nx_loader.entry_symbol, (unsigned long long)nx_loader.entry_address,
          (unsigned long long)nx_loader.relocated, (unsigned long long)nx_loader.cross,
          (unsigned long long)nx_loader.unresolved);
  for (uint32_t i = 0; i < nx_loader.modules; i++) {
    NxModule *m = &nx_loader.mod[i];
    fprintf(stderr, "[loader] %-8s base=%#010llx size=%#llx text_end=%#llx syms=%u relocs=%u (cross %llu, unresolved %llu)\n",
            m->name, (unsigned long long)m->base, (unsigned long long)m->size,
            (unsigned long long)m->text_end, m->nsym, m->nreloc,
            (unsigned long long)m->reloc_cross, (unsigned long long)m->reloc_unresolved);
  }
}
