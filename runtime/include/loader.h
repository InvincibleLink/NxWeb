// Portable guest module loader: raw image + TOTKTAB1 tables + relocations.
#pragma once

#include <stdint.h>
#include <stddef.h>

#define NX_MAX_MODULES 4
#define NX_STUB_BASE 0x09000000ull
#define NX_STUB_STRIDE 16

typedef struct {
  char name[16];
  uint64_t base;
  uint64_t size;
  uint64_t text_end;
  uint64_t entry;
  uint64_t file_size;
  uint64_t ro_off, data_off, patch_off, key_off;
  uint64_t init_array, init_size;
  uint32_t nsym, nreloc;
  uint64_t reloc_ok, reloc_unresolved, reloc_cross;
} NxModule;

typedef struct {
  char entry_symbol[128];
  uint64_t entry_address;
  uint64_t unresolved;
  uint64_t relocated;
  uint64_t cross;
  uint32_t modules;
  NxModule mod[NX_MAX_MODULES];
} NxLoader;

extern NxLoader nx_loader;

// data_dir holds raw/<name>.img and native-reference/build-game-data-botw160/runtime-tables.bin
int nx_loader_init(const char *data_dir);
uint64_t nx_module_base(const char *name);
uint64_t nx_symbol_addr(const char *symbol);
void nx_loader_report(void);
void nx_run_init_arrays(void *ctx);
void nx_run_init_arrays_named(void *ctx, const char *name);
void nx_run_fini_arrays(void *ctx);
