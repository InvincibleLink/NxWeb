// Host-side nn::fs replacement, like MacNativeGames' fs_host.c (MIT).
//
// The game imports the nn::fs API from the sdk; the AOT dispatcher intercepts
// those entry points (see overrides.c) and runs these host implementations
// instead of the client library + fsp-srv IPC. RomFS paths read through the
// Range-bridge backend; save/temp/cache storage is an in-memory VFS for now
// (OPFS persistence lands with saves in R8). Unimplemented/unknown paths fail
// with the real nn::fs result codes rather than silently succeeding.
#include "cpu.h"
#include "romfs.h"
#include <pthread.h>

#define R_PATH_NOT_FOUND 0x202u
#define R_ALREADY_EXISTS 0x402u

#define FS_MAX_FILES 512
#define FS_MAX_PATH 256

enum { M_ROM = 0, M_SAVE = 1, M_TEMP = 2, M_CACHE = 3 };

typedef struct {
  int used;
  int kind;          /* M_ROM or a writable mount */
  uint64_t off, size; /* M_ROM: offset in romfs.bin */
  uint8_t *data;      /* writable mounts: host buffer */
  char path[FS_MAX_PATH];
} FsFile;

static FsFile g_files[FS_MAX_FILES];
static char g_dirs[64];      /* directory handles: 1 = used */
static int g_has_save;

/* ---------- guest pointers / paths ---------- */
static char *guest_str(Ctx *c, uint64_t a, char *buf, size_t cap) {
  if (!a) return NULL;
  uint64_t p = nx_g2p(a, 1, c->pc);
  size_t i = 0;
  while (i + 1 < cap && p + i < nx_mem_size) {
    char ch = (char)nx_mem[p + i];
    if (!ch) break;
    buf[i++] = ch;
  }
  buf[i] = 0;
  return buf;
}

static const char *skip_slashes(const char *p) {
  while (*p == '/') p++;
  return p;
}

/* "rom:/x", "save:/x", "temp:/x", "cache:/x" -> mount kind + rest.  The game
   mounts the RomFS under its own name (BOTW uses "content"), so remember every
   MountRom name instead of assuming the literal "rom". */
static char g_rom_mounts[4][64];
static int g_rom_mount_count;
static int is_rom_mount(const char *s, size_t n) {
  if (n == 3 && !strncmp(s, "rom", 3)) return 1;
  for (int i = 0; i < g_rom_mount_count; i++)
    if (strlen(g_rom_mounts[i]) == n && !strncmp(s, g_rom_mounts[i], n)) return 1;
  return 0;
}
static int mount_of(const char *path, const char **rest) {
  const char *s = skip_slashes(path);
  const char *colon = strchr(s, ':');
  if (!colon) return -1;
  size_t n = (size_t)(colon - s);
  const char *r = skip_slashes(colon + 1);
  if (is_rom_mount(s, n)) { *rest = r; return M_ROM; }
  if (n == 4 && !strncmp(s, "save", 4)) { *rest = r; return M_SAVE; }
  if (n == 4 && !strncmp(s, "temp", 4)) { *rest = r; return M_TEMP; }
  if (n == 5 && !strncmp(s, "cache", 5)) { *rest = r; return M_CACHE; }
  return -1;
}

/* TEMP DEBUG: guest frame-pointer backtrace. */
static void guest_bt(Ctx *c, const char *tag) {
  uint64_t fp = c->x[29];
  static unsigned bn;
  if (bn++ > 3) return;
  fprintf(stderr, "[bt] %s pc=%#llx tid=%u%s\n", tag, (unsigned long long)c->pc,
          nx_host_tid(), nx_is_boot_thread() ? "M" : "");
  for (int i = 0; i < 14; i++) {
    if (fp < 0x1000 || fp > nx_mem_size - 16) break;
    uint64_t nfp = nx_ld64(c, fp);
    uint64_t lr = nx_ld64(c, fp + 8);
    fprintf(stderr, "[bt]   #%d lr=%#llx fp=%#llx\n", i,
            (unsigned long long)lr, (unsigned long long)fp);
    if (nfp <= fp) break;
    fp = nfp;
  }
}

static FsFile *file_for(Ctx *c, uint64_t h) {  (void)c;
  if (h == 0 || h > FS_MAX_FILES) return NULL;
  FsFile *f = &g_files[h - 1];
  return f->used ? f : NULL;
}

static FsFile *find_vfile(const char *path) {
  for (int i = 0; i < FS_MAX_FILES; i++)
    if (g_files[i].used && g_files[i].kind != M_ROM && !strcmp(g_files[i].path, path))
      return &g_files[i];
  return NULL;
}

static FsFile *alloc_file(void) {
  for (int i = 0; i < FS_MAX_FILES; i++)
    if (!g_files[i].used) {
      memset(&g_files[i], 0, sizeof g_files[i]);
      g_files[i].used = 1;
      return &g_files[i];
    }
  return NULL;
}

static uint64_t handle_of(FsFile *f) { return (uint64_t)(f - g_files) + 1; }

static int vfile_resize(FsFile *f, uint64_t size) {
  if (size > 0x4000000ull) return R_PATH_NOT_FOUND; /* 64 MiB per file cap */
  uint8_t *p = realloc(f->data, (size_t)(size ? size : 1));
  if (!p) return R_PATH_NOT_FOUND;
  if (size > f->size) memset(p + f->size, 0, (size_t)(size - f->size));
  f->data = p;
  f->size = size;
  return 0;
}

/* ---------- mount / query ---------- */
void nx_fs_query_rom_cache(Ctx *c) {
  /* The Range backend owns its index/cache on the host. MountRom below does
     not consume the SDK's guest cache buffer, so its required size is zero.
     Advertising a placeholder 64 MiB made FileDeviceMgr retain that unused
     allocation and starved the later scene/model heaps. */
  if (c->x[0]) nx_st64(c, c->x[0], 0);
  c->x[0] = 0;
}
void nx_fs_query_aoc_cache(Ctx *c) {
  if (c->x[1]) nx_st64(c, c->x[1], 0x4000000ull);
  c->x[0] = 0;
}
void nx_fs_mount_rom(Ctx *c) {
  char a[FS_MAX_PATH];
  const char *pa = guest_str(c, c->x[0], a, sizeof a);
  if (pa && *pa) {
    int known = 0;
    for (int i = 0; i < g_rom_mount_count; i++)
      if (!strcmp(g_rom_mounts[i], pa)) known = 1;
    if (!known && g_rom_mount_count < 4)
      snprintf(g_rom_mounts[g_rom_mount_count++], 64, "%s", pa);
  }
  c->x[0] = 0;
}
void nx_fs_mount_aoc(Ctx *c) { c->x[0] = R_PATH_NOT_FOUND; }
void nx_fs_can_mount(Ctx *c) { c->x[0] = 1; }
void nx_fs_commit(Ctx *c) { c->x[0] = 0; }
void nx_fs_mount_vfs(Ctx *c) { c->x[0] = 0; }         /* MountSaveData / Temporary / Cache */
void nx_fs_unmount(Ctx *c) { c->x[0] = 0; }
void nx_fs_mount_save(Ctx *c) { g_has_save = 1; c->x[0] = 0; }
void nx_fs_is_mounted(Ctx *c) {
  char path[FS_MAX_PATH]; const char *rest;
  const char *p = guest_str(c, c->x[0], path, sizeof path);
  c->x[0] = (p && mount_of(p, &rest) >= 0) ? 1 : 0;
}

/* ---------- open / close ---------- */
/* TEMP DEBUG: cumulative file I/O counters for the loader investigation. */
uint64_t nx_fs_opens, nx_fs_reads, nx_fs_bytes;

void nx_fs_open(Ctx *c) {
  nx_fs_opens++;
  uint64_t out = c->x[0];
  char path[FS_MAX_PATH];
  const char *p = guest_str(c, c->x[1], path, sizeof path);
  const char *rest = NULL;
  if (!p) { c->x[0] = R_PATH_NOT_FOUND; return; }
  int kind = mount_of(p, &rest);
  FsFile *f = NULL;
  if (kind == M_ROM) {
    uint64_t off = 0, size = 0;
    int found = nx_romfs_lookup(rest, &off, &size);
    if (found != 0) found = nx_romfs_lookup_alias(rest, &off, &size);
    if (found != 0) { c->x[0] = R_PATH_NOT_FOUND;
      { static unsigned fn; if (fn++ < 120) fprintf(stderr, "[fs] MISS %s\n", p); }
      return; }
    f = alloc_file();
    if (!f) { c->x[0] = R_PATH_NOT_FOUND; return; }
    f->kind = M_ROM; f->off = off; f->size = size;
  } else if (kind >= 0) {
    f = find_vfile(p);
    if (!f) { c->x[0] = R_PATH_NOT_FOUND;
      { static unsigned fn; if (fn++ < 120) fprintf(stderr, "[fs] MISS %s\n", p); }
      return; }
  } else {
    c->x[0] = R_PATH_NOT_FOUND;
    { static unsigned fn; if (fn++ < 120) fprintf(stderr, "[fs] MISS %s\n", p); }
    return;
  }
  if (out) nx_st32(c, out, (uint32_t)handle_of(f));
  { static unsigned on; if (on++ < 200)
      fprintf(stderr, "[fs] open %s off=%#llx size=%#llx tid=%u%s lr=%#llx\n", p,
              (unsigned long long)f->off, (unsigned long long)f->size,
              nx_host_tid(), nx_is_boot_thread() ? "M" : "",
              (unsigned long long)c->x[30]); }
  if (f->size == 0x600b4aull) guest_bt(c, "open-common-sblarc");
  c->x[0] = 0;
}

void nx_fs_get_size(Ctx *c) {
  FsFile *f = file_for(c, c->x[1]);
  if (!f) { c->x[0] = R_PATH_NOT_FOUND; return; }
  { static unsigned gn; if (gn++ < 300 && f->size >= 0x1000)
      fprintf(stderr, "[fs] getsize tid=%u%s h=%#llx size=%#llx lr=%#llx\n",
              nx_host_tid(), nx_is_boot_thread() ? "M" : "",
              (unsigned long long)c->x[1], (unsigned long long)f->size,
              (unsigned long long)c->x[30]); }
  if (c->x[0]) nx_st64(c, c->x[0], f->size);
  c->x[0] = 0;
}

static uint32_t fs_read(Ctx *c, uint64_t h, uint64_t off, uint64_t buf, uint64_t n) {
  nx_fs_reads++; nx_fs_bytes += n;
  FsFile *f = file_for(c, h);
  if (!f || off > f->size) return R_PATH_NOT_FOUND;
  if (off + n > f->size) n = f->size - off;
  { static unsigned rn; if (rn++ < 400)
      fprintf(stderr, "[fs] read h=%#llx off=%#llx n=%#llx file_off=%#llx\n",
              (unsigned long long)h, (unsigned long long)off, (unsigned long long)n,
              (unsigned long long)f->off); }
  if (n) {
    uint64_t dst = nx_g2p(buf, (size_t)n, c->pc);
    if (f->kind == M_ROM) {
      int got = nx_romfs_read(f->off + off, nx_mem + dst, (size_t)n);
      if (n <= 16) fprintf(stderr, "[fs] xhr file=%#llx got=%d\n",
                           (unsigned long long)f->size, got);
      if (got < 0) return R_PATH_NOT_FOUND;
      n = (uint64_t)got;
    } else {
      memcpy(nx_mem + dst, f->data + off, (size_t)n);
    }
    /* Record only bytes actually returned, including short host reads. */
    if (nx_write_trace_enabled) nx_write_trace_span(c, buf, dst, (size_t)n, 3);
    /* TEMP DEBUG: direct RomFS/file reads write through host pointers and
       bypass nx_watch_store. Scan destinations in application heap, placement
       heap and guest-stack regions for the exact tagged pointer. */
    if ((dst < 0xcd500000ull && dst + n > 0x0a000000ull) ||
        (dst < 0xcaa37830ull && dst + n > 0xb5a37830ull) ||
        (dst < 0x10000000ull && dst + n > 0x06000000ull)) {
      extern void nx_scan_tagged(Ctx *, uint64_t, uint64_t, const char *);
      nx_scan_tagged(c, dst, n, "fsread-dst");
    }
    if (f->size == 0x1d8102ull) { }
    if (f->size == 0x600b4aull) guest_bt(c, "read-common-sblarc");
    { static unsigned an; if (an++ < 300 && f->size >= 0x1000) {        uint64_t dp = nx_g2p(buf, 8, c->pc);
        fprintf(stderr, "[fs] bigread tid=%u%s file=%#llx off=%#llx n=%#llx lr=%#llx dst=%#llx b=%02x%02x%02x%02x\n",
                nx_host_tid(), nx_is_boot_thread() ? "M" : "",
                (unsigned long long)f->size, (unsigned long long)off,
                (unsigned long long)n, (unsigned long long)c->x[30],
                (unsigned long long)buf, (unsigned)nx_mem[dp],
                (unsigned)nx_mem[dp + 1], (unsigned)nx_mem[dp + 2], (unsigned)nx_mem[dp + 3]);
    } }
  }
  return 0;
}

void nx_fs_read(Ctx *c) { c->x[0] = fs_read(c, c->x[0], c->x[1], c->x[2], c->x[3]); }
void nx_fs_read_out(Ctx *c) {
  uint32_t r = fs_read(c, c->x[1], c->x[2], c->x[3], c->x[4]);
  if (r == 0 && c->x[0]) {
    /* report the number of bytes actually read */
    FsFile *f = file_for(c, c->x[1]);
    uint64_t n = f ? (c->x[2] + c->x[4] > f->size ? f->size - c->x[2] : c->x[4]) : 0;
    nx_st64(c, c->x[0], n);
  }
  c->x[0] = r;
}
void nx_fs_read_opt(Ctx *c) { nx_fs_read(c); }
void nx_fs_read_opt_out(Ctx *c) { nx_fs_read_out(c); }

void nx_fs_write(Ctx *c) { /* WriteFile(handle, off, buf, size, option) */
  FsFile *f = file_for(c, c->x[0]);
  if (!f || f->kind == M_ROM) { c->x[0] = R_PATH_NOT_FOUND; return; }
  uint64_t off = c->x[1], buf = c->x[2], n = c->x[3];
  if (off + n > f->size) { int r = vfile_resize(f, off + n); if (r) { c->x[0] = r; return; } }
  if (n) {
    uint64_t src = nx_g2p(buf, (size_t)n, c->pc);
    memcpy(f->data + off, nx_mem + src, (size_t)n);
  }
  if (f->kind == M_SAVE) g_has_save = 1;
  c->x[0] = 0;
}

void nx_fs_set_size(Ctx *c) {
  FsFile *f = file_for(c, c->x[0]);
  if (!f || f->kind == M_ROM) { c->x[0] = R_PATH_NOT_FOUND; return; }
  c->x[0] = vfile_resize(f, c->x[1]);
}

void nx_fs_flush(Ctx *c) { c->x[0] = 0; }

void nx_fs_close(Ctx *c) {
  FsFile *f = file_for(c, c->x[0]);
  if (f) {
    { static unsigned cn; if (cn++ < 300 && f->size >= 0x1000)
        fprintf(stderr, "[fs] close tid=%u%s h=%#llx size=%#llx lr=%#llx\n",
                nx_host_tid(), nx_is_boot_thread() ? "M" : "",
                (unsigned long long)c->x[0], (unsigned long long)f->size,
                (unsigned long long)c->x[30]); }
    if (f->kind != M_ROM) free(f->data);
    memset(f, 0, sizeof *f);
  }
  c->x[0] = 0;
}

/* ---------- directory / path operations ---------- */
void nx_fs_entry_type(Ctx *c) {
  uint64_t out = c->x[0];
  char path[FS_MAX_PATH];
  const char *p = guest_str(c, c->x[1], path, sizeof path);
  const char *rest = NULL;
  int kind = p ? mount_of(p, &rest) : -1;
  if (kind < 0) { c->x[0] = R_PATH_NOT_FOUND; return; }
  int file = 0;
  if (kind == M_ROM) {
    uint64_t off, size;
    file = nx_romfs_lookup(rest, &off, &size) == 0;
  } else {
    file = find_vfile(p) != NULL;
  }
  if (out) nx_st32(c, out, file ? 1 : 0); /* 1 = file, 0 = directory */
  c->x[0] = 0;
}

void nx_fs_create_file(Ctx *c) {
  char path[FS_MAX_PATH];
  const char *p = guest_str(c, c->x[0], path, sizeof path);
  const char *rest = NULL;
  int kind = p ? mount_of(p, &rest) : -1;
  if (kind <= 0) { c->x[0] = R_PATH_NOT_FOUND; return; } /* writable mounts only */
  if (find_vfile(p)) { c->x[0] = R_ALREADY_EXISTS; return; }
  FsFile *f = alloc_file();
  if (!f) { c->x[0] = R_PATH_NOT_FOUND; return; }
  f->kind = kind;
  snprintf(f->path, sizeof f->path, "%s", p);
  /* allocate later on write or now for the requested size */
  uint64_t size = c->x[1];
  if (size && vfile_resize(f, size) != 0) { memset(f, 0, sizeof *f); c->x[0] = R_PATH_NOT_FOUND; return; }
  if (kind == M_SAVE) g_has_save = 1;
  c->x[0] = 0;
}

void nx_fs_delete_file(Ctx *c) {
  char path[FS_MAX_PATH];
  const char *p = guest_str(c, c->x[0], path, sizeof path);
  FsFile *f = p ? find_vfile(p) : NULL;
  if (!f) { c->x[0] = R_PATH_NOT_FOUND; return; }
  free(f->data);
  memset(f, 0, sizeof *f);
  c->x[0] = 0;
}

void nx_fs_rename_file(Ctx *c) {
  char from[FS_MAX_PATH], to[FS_MAX_PATH];
  const char *a = guest_str(c, c->x[0], from, sizeof from);
  const char *b = guest_str(c, c->x[1], to, sizeof to);
  FsFile *f = a ? find_vfile(a) : NULL;
  if (!f) { c->x[0] = R_PATH_NOT_FOUND; return; }
  if (!b || find_vfile(b)) { c->x[0] = b ? R_ALREADY_EXISTS : R_PATH_NOT_FOUND; return; }
  snprintf(f->path, sizeof f->path, "%s", b);
  c->x[0] = 0;
}

void nx_fs_create_dir(Ctx *c) { c->x[0] = 0; }
void nx_fs_delete_dir(Ctx *c) { c->x[0] = 0; }

void nx_fs_open_dir(Ctx *c) {
  uint64_t out = c->x[0];
  { char path[FS_MAX_PATH];
    const char *p = guest_str(c, c->x[1], path, sizeof path);
    fprintf(stderr, "[fs] opendir %s tid=%u lr=%#llx\n", p ? p : "(null)",
            nx_host_tid(), (unsigned long long)c->x[30]); }
  for (int i = 0; i < (int)sizeof g_dirs; i++)
    if (!g_dirs[i]) {
      g_dirs[i] = 1;
      if (out) nx_st32(c, out, (uint32_t)(i + 1));
      c->x[0] = 0; return;
    }
  c->x[0] = R_PATH_NOT_FOUND;
}

void nx_fs_read_dir(Ctx *c) {
  if (c->x[0]) nx_st64(c, c->x[0], 0); /* no entries yet */
  c->x[0] = 0;
}

void nx_fs_close_dir(Ctx *c) {
  if (c->x[0] && c->x[0] <= sizeof g_dirs) g_dirs[c->x[0] - 1] = 0;
  c->x[0] = 0;
}

void nx_fs_dir_count(Ctx *c) {
  if (c->x[0]) nx_st64(c, c->x[0], 0);
  c->x[0] = 0;
}

void nx_fs_space(Ctx *c) {
  if (c->x[0]) nx_st64(c, c->x[0], 0x10000000ull); /* 256 MiB free */
  c->x[0] = 0;
}

void nx_fs_is_save_existing(Ctx *c) {
  if (c->x[0]) nx_st8(c, c->x[0], g_has_save ? 1 : 0);
  c->x[0] = 0;
}
void nx_fs_is_save_existing_bool(Ctx *c) { c->x[0] = g_has_save ? 1 : 0; }

void nx_fs_save_data_size(Ctx *c) {
  if (c->x[0]) nx_st64(c, c->x[0], 0);
  if (c->x[1]) nx_st64(c, c->x[1], 0);
  c->x[0] = 0;
}
void nx_fs_save_data_size_max(Ctx *c) {
  if (c->x[0]) nx_st64(c, c->x[0], 0x1000000ull);
  if (c->x[1]) nx_st64(c, c->x[1], 0x1000000ull);
  c->x[0] = 0;
}

void nx_fs_ok(Ctx *c) { c->x[0] = 0; }
void nx_fs_noop_out0(Ctx *c) { if (c->x[0]) nx_st64(c, c->x[0], 0); c->x[0] = 0; }
void nx_fs_allocator(Ctx *c) { c->x[0] = 0; }
void nx_fs_fs_context_get(Ctx *c) { c->x[0] = 0; }
void nx_fs_fs_context_set(Ctx *c) { c->x[0] = 0; }
