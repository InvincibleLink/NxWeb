#include "cpu.h"
#include "ipc.h"
#include "romfs.h"
#include <pthread.h>
#include <string.h>

#define CMIF_IN_MAGIC 0x49434653u   /* "SFCI" */
#define CMIF_OUT_MAGIC 0x4f434653u  /* "SFCO" */
#define POINTER_BUFFER_SIZE 0x8000

enum { T_CLOSE = 2, T_REQUEST = 4, T_CONTROL = 5, T_REQUEST_CTX = 6, T_CONTROL_CTX = 7, T_TIPC_CLOSE = 15, T_TIPC_BASE = 16 };

#define MAX_SESSIONS 64
static IpcSession *g_sessions[MAX_SESSIONS];
static uint32_t g_trace_requests;

static void *g2p(uint64_t addr, size_t size) {
  if (addr > nx_mem_size || size > nx_mem_size - addr) return NULL;
  return nx_mem + addr;
}

void *ipc_guest(uint64_t addr, uint64_t size) {
  if (!addr && size) return NULL;
  if (addr + size < addr) return NULL;
  return g2p(addr, (size_t)size);
}

const void *ipc_arg(const IpcRequest *rq, uint32_t off, uint32_t n) {
  if (off + n > rq->data_size) return NULL;
  return rq->data + off;
}

void ipc_out(IpcResponse *rs, const void *p, uint32_t n) {
  if (rs->data_size + n > sizeof rs->data) return;
  memcpy(rs->data + rs->data_size, p, n);
  rs->data_size += n;
}

static uint32_t session_add(IpcSession *s) {
  for (uint32_t i = 0; i < MAX_SESSIONS; i++) {
    if (!g_sessions[i]) { g_sessions[i] = s; return 0x100 + i; }
  }
  free(s);
  return 0;
}

uint32_t nx_ipc_new_session(const char *name, IpcHandler handler, void *state) {
  IpcSession *s = calloc(1, sizeof *s);
  if (!s) return 0;
  snprintf(s->name, sizeof s->name, "%s", name);
  s->handler = handler; s->state = state; s->domain = 0;
  return session_add(s);
}

/* DuplicateSession / CloneCurrentObject: a new session to the same service, and
   a domain session stays a domain session (cmif client semantics). */
static uint32_t session_clone(IpcSession *s) {
  IpcSession *n = calloc(1, sizeof *n);
  if (!n) return 0;
  snprintf(n->name, sizeof n->name, "%s", s->name);
  n->handler = s->handler; n->state = s->state; n->domain = s->domain;
  return session_add(n);
}

void *nx_ipc_handle_get(uint32_t h, int session) {
  (void)session;
  uint32_t i = h - 0x100;
  return (i < MAX_SESSIONS) ? g_sessions[i] : NULL;
}

/* ---------- kernel events ---------- */
#define MAX_EVENTS 32
typedef struct {
  int used, auto_clear, signaled;
  pthread_mutex_t mu;
  pthread_cond_t cv;
} NxEvent;
static NxEvent g_events[MAX_EVENTS];
static pthread_mutex_t g_events_mu = PTHREAD_MUTEX_INITIALIZER;

static NxEvent *event_of(uint32_t h) {
  if (h < NX_EVENT_BASE || h >= NX_EVENT_BASE + MAX_EVENTS) return NULL;
  NxEvent *e = &g_events[h - NX_EVENT_BASE];
  return e->used ? e : NULL;
}

uint32_t nx_event_create(int auto_clear) {
  pthread_mutex_lock(&g_events_mu);
  for (uint32_t i = 0; i < MAX_EVENTS; i++) {
    NxEvent *e = &g_events[i];
    if (e->used) continue;
    memset(e, 0, sizeof *e);
    pthread_mutex_init(&e->mu, NULL);
    pthread_cond_init(&e->cv, NULL);
    e->used = 1; e->auto_clear = auto_clear;
    pthread_mutex_unlock(&g_events_mu);
    return NX_EVENT_BASE + i;
  }
  pthread_mutex_unlock(&g_events_mu);
  return 0;
}

void nx_event_signal(uint32_t h) {
  NxEvent *e = event_of(h);
  fprintf(stderr, "[evw] signal h=%#x tid=%p\n", h, (void *)(uintptr_t)pthread_self());
  if (!e) return;
  pthread_mutex_lock(&e->mu);
  e->signaled = 1;
  pthread_cond_broadcast(&e->cv);
  pthread_mutex_unlock(&e->mu);
}

void nx_event_close(uint32_t h) {
  NxEvent *e = event_of(h);
  if (!e) return;
  pthread_mutex_lock(&e->mu);
  e->used = 0;
  pthread_cond_broadcast(&e->cv);
  pthread_mutex_unlock(&e->mu);
}

int nx_event_known(uint32_t h) { return event_of(h) != NULL; }

int nx_event_signaled(uint32_t h) {
  NxEvent *e = event_of(h);
  if (!e) return 0;
  pthread_mutex_lock(&e->mu);
  int s = e->signaled;
  pthread_mutex_unlock(&e->mu);
  return s;
}

uint32_t nx_event_wait(uint32_t h, uint64_t timeout_ns) {
  NxEvent *e = event_of(h);
  fprintf(stderr, "[evw] wait h=%#x timeout=%#llx tid=%p\n", h,
          (unsigned long long)timeout_ns, (void *)(uintptr_t)pthread_self());
  if (!e) return 0;
  if (timeout_ns == 0) {
    pthread_mutex_lock(&e->mu);
    int s = e->signaled;
    if (s && e->auto_clear) e->signaled = 0;
    pthread_mutex_unlock(&e->mu);
    return s ? 0 : 0xEA01;
  }
  struct timespec ts = {0, 0};
  if (timeout_ns != UINT64_MAX) {
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += (time_t)(timeout_ns / 1000000000ull);
    ts.tv_nsec += (long)(timeout_ns % 1000000000ull);
    if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
  }
  pthread_mutex_lock(&e->mu);
  while (!e->signaled) {
    int rc = (timeout_ns == UINT64_MAX) ? pthread_cond_wait(&e->cv, &e->mu)
                                        : pthread_cond_timedwait(&e->cv, &e->mu, &ts);
    if (rc != 0) break;
  }
  uint32_t result = 0xEA01;
  if (e->signaled) {
    result = 0;
    if (e->auto_clear) e->signaled = 0;
  }
  pthread_mutex_unlock(&e->mu);
  return result;
}

static void session_close(uint32_t h) {
  uint32_t i = h - 0x100;
  if (i < MAX_SESSIONS && g_sessions[i]) { free(g_sessions[i]); g_sessions[i] = NULL; }
}

/* ---------- HIPC framing (MacNativeGames runtime/ipc.c, MIT) ---------- */
static uint64_t static_addr(const uint32_t *d) {
  return d[1] | ((uint64_t)((d[0] >> 12) & 0xf) << 32) | ((uint64_t)((d[0] >> 6) & 0x3f) << 36);
}
static uint64_t buffer_addr(const uint32_t *d) {
  return d[1] | ((uint64_t)((d[2] >> 28) & 0xf) << 32) | ((uint64_t)((d[2] >> 2) & 0x3fffff) << 36);
}
static uint64_t buffer_size(const uint32_t *d) {
  return d[0] | ((uint64_t)((d[2] >> 24) & 0xf) << 32);
}

static void parse(const uint32_t *m, IpcRequest *rq, const uint32_t **data_words, unsigned *ndata) {
  memset(rq, 0, sizeof *rq);
  rq->type = m[0] & 0xffff;
  rq->nx = (m[0] >> 16) & 0xf; rq->na = (m[0] >> 20) & 0xf;
  rq->nb = (m[0] >> 24) & 0xf; rq->nw = (m[0] >> 28) & 0xf;
  *ndata = m[1] & 0x3ff;
  unsigned recv_mode = (m[1] >> 10) & 0xf, special = m[1] >> 31;
  const uint32_t *p = m + 2;
  if (special) {
    uint32_t h = *p++;
    rq->has_pid = h & 1; rq->ncopy = (h >> 1) & 0xf; rq->nmove = (h >> 5) & 0xf;
    if (rq->has_pid) { memcpy(&rq->pid, p, 8); p += 2; }
    for (unsigned i = 0; i < rq->ncopy; i++) rq->copy[i] = *p++;
    for (unsigned i = 0; i < rq->nmove; i++) rq->move[i] = *p++;
  }
  for (unsigned i = 0; i < rq->nx; i++, p += 2) rq->x[i] = (IpcBuffer){static_addr(p), p[0] >> 16, p[0] & 0x3f};
  IpcBuffer *lists[3] = {rq->a, rq->b, rq->w};
  unsigned counts[3] = {rq->na, rq->nb, rq->nw};
  for (unsigned k = 0; k < 3; k++)
    for (unsigned i = 0; i < counts[k]; i++, p += 3)
      lists[k][i] = (IpcBuffer){buffer_addr(p), buffer_size(p), i};
  *data_words = p;
  const uint32_t *recv = p + *ndata;
  rq->nc = recv_mode == 2 ? 1 : recv_mode > 2 ? recv_mode - 2 : 0;
  for (unsigned i = 0; i < rq->nc; i++, recv += 2)
    rq->c[i] = (IpcBuffer){recv[0] | ((uint64_t)(recv[1] & 0xffff) << 32), recv[1] >> 16, i};
  if ((const uint8_t *)recv - (const uint8_t *)m > IPC_MSG_BYTES) {
    fprintf(stderr, "[ipc] request exceeds message buffer\n");
    abort();
  }
}

static void respond(uint32_t *m, int tipc, int ctx, IpcResponse *rs) {
  uint32_t out[IPC_MSG_BYTES / 4];
  memset(out, 0, sizeof out);
  unsigned special = rs->ncopy || rs->nmove;
  uint32_t *p = out + 2;
  if (special) {
    *p++ = (rs->ncopy << 1) | (rs->nmove << 5);
    for (unsigned i = 0; i < rs->ncopy; i++) *p++ = rs->copy[i];
    for (unsigned i = 0; i < rs->nmove; i++) *p++ = rs->move[i];
  }
  for (unsigned i = 0; i < rs->nxout; i++, p += 2) {
    uint64_t a = rs->xout[i].addr;
    p[0] = (rs->xout[i].index & 0x3f) | (uint32_t)(((a >> 36) & 0x3f) << 6) |
           (uint32_t)(((a >> 32) & 0xf) << 12) | (uint32_t)(rs->xout[i].size << 16);
    p[1] = (uint32_t)a;
  }
  uint8_t *words = (uint8_t *)p, *payload;
  unsigned header = tipc ? 4 : 16;
  uint8_t *aligned = (uint8_t *)out + (((words - (uint8_t *)out) + 15) & ~15u);
  if (ctx && !tipc) { memset(aligned, 0, 16); payload = aligned + 16; }
  else payload = tipc ? words : aligned;
  unsigned used = (unsigned)(payload - words) + header + rs->data_size;
  unsigned nwords = tipc ? (used + 3) / 4 : (used + 16 + 3) / 4;
  if ((size_t)(words - (uint8_t *)out) + nwords * 4 > IPC_MSG_BYTES) {
    fprintf(stderr, "[ipc] response exceeds message buffer\n");
    abort();
  }
  if (tipc) memcpy(payload, &rs->result, 4);
  else {
    uint32_t h[4] = {CMIF_OUT_MAGIC, 0, rs->result, 0};
    memcpy(payload, h, 16);
  }
  memcpy(payload + header, rs->data, rs->data_size);
  out[0] = (rs->nxout & 0xf) << 16;
  out[1] = (nwords & 0x3ff) | (special ? 1u << 31 : 0);
  memcpy(m, out, IPC_MSG_BYTES);
  fprintf(stderr, "[ipc] resp out0=%08x out1=%08x @10=%08x %08x %08x %08x @20=%08x %08x\n",
          out[0], out[1], m[4], m[5], m[6], m[7], m[8], m[9]);
}

/* ---------- generic service ---------- */
static void generic_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
  fprintf(stderr, "[ipc] %s cmd %u type %u data %u (generic success)\n",
          s->name, rq->cmd, rq->type, rq->data_size);
  rs->result = 0;
}

static void sm_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs);

static uint64_t lang_code(unsigned i) {
  static const char *codes[] = {"ja","en-US","fr","de","it","es","zh-CN","ko","nl","pt","ru","zh-TW",
                                "en-GB","fr-CA","es-419","zh-Hans","zh-Hant","pt-BR"};
  uint64_t v = 0; memcpy(&v, codes[i % 18], strlen(codes[i % 18])); return v;
}

static void set_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
  (void)s;
  switch (rq->cmd) {
    case 0: { uint64_t v = lang_code(1); ipc_out(rs, &v, sizeof v); return; }       /* GetLanguageCode */
    case 1: { int32_t n = 15; ipc_out(rs, &n, sizeof n); return; }                  /* avail count v1 */
    case 2: {                                                                        /* MakeLanguageCode */
      int32_t lang = 0; if (ipc_arg(rq, 0, 4)) memcpy(&lang, ipc_arg(rq, 0, 4), 4);
      uint64_t v = lang_code((unsigned)(lang < 0 ? 0 : lang)); ipc_out(rs, &v, sizeof v); return;
    }
    case 3: { int32_t n = 15; ipc_out(rs, &n, sizeof n); return; }
    case 4: { int32_t region = 1; ipc_out(rs, &region, sizeof region); return; }    /* GetRegionCode */
    case 5: { int32_t n = 0; ipc_out(rs, &n, sizeof n); return; }
    case 6: { int32_t n = 18; ipc_out(rs, &n, sizeof n); return; }
    case 8: { uint8_t quest = 0; ipc_out(rs, &quest, sizeof quest); return; }
    default:
      fprintf(stderr, "[ipc] set cmd %u (generic success)\n", rq->cmd);
      rs->result = 0; return;
  }
}

static void lm_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
  (void)s;
  if (rq->cmd == 1) { /* OpenLogger */
    uint32_t h = nx_ipc_new_session("lm:logger", generic_handler, NULL);
    if (h) rs->move[rs->nmove++] = h;
    rs->result = 0; return;
  }
  rs->result = 0;
}

static void apm_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
  (void)s;
  if (rq->cmd == 0) { /* OpenSession */
    uint32_t h = nx_ipc_new_session("apm:session", generic_handler, NULL);
    if (h) rs->move[rs->nmove++] = h;
  }
  rs->result = 0;
}

static void applet_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
  (void)s;
  if (rq->cmd == 0) {
    uint32_t a = nx_ipc_new_session("appletOE:proxy", generic_handler, NULL);
    uint32_t b = nx_ipc_new_session("appletOE:proxy", generic_handler, NULL);
    if (a) rs->move[rs->nmove++] = a;
    if (b) rs->move[rs->nmove++] = b;
  }
  rs->result = 0;
}

static void aoc_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
  (void)s;
  switch (rq->cmd) {
    case 0: rs->result = 0; return;
    case 1: { /* CountAddOnContent */
      uint32_t n = 2; ipc_out(rs, &n, sizeof n); return;
    }
    case 2: { /* ListAddOnContent */
      uint32_t n = 2; ipc_out(rs, &n, sizeof n); return;
    }
    case 3: { /* GetAddOnContentBaseId */
      uint64_t id = 0x01007EF00011F000ull; ipc_out(rs, &id, sizeof id); return;
    }
    case 4: rs->result = 0; return;
    default: rs->result = 0; return;
  }
}

static void pctl_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
  (void)s;
  switch (rq->cmd) {
    case 0: rs->result = 0; return;
    case 1: { uint64_t t = 0; ipc_out(rs, &t, sizeof t); return; }
    case 2: { uint8_t buf[0x40]; memset(buf, 0, sizeof buf); ipc_out(rs, buf, sizeof buf); return; }
    default: rs->result = 0; return;
  }
}

static void fsrom_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
  fprintf(stderr, "[fsrom] cmd=%u type=%u data=%u handles=%u/%u\n",
          rq->cmd, rq->type, rq->data_size, rq->ncopy, rq->nmove);
  if (rq->cmd == 4) { /* IStorage::GetSize */
    uint64_t size = 15131979952ull;
    ipc_out(rs, &size, sizeof size);
    rs->result = 0;
    return;
  }
  if (rq->cmd == 0) { /* IStorage::Read(offset, size, out) */
    uint64_t off = 0, size = 0;
    if (rq->data_size >= 8) memcpy(&off, rq->data, 8);
    if (rq->data_size >= 16) memcpy(&size, rq->data + 8, 8);
    IpcBuffer b = rq->x[0];
    fprintf(stderr, "[fsrom] Read off=%llu size=%llu buf=%#llx/%llu\n",
            (unsigned long long)off, (unsigned long long)size,
            (unsigned long long)b.addr, (unsigned long long)b.size);
    if (b.addr && size <= b.size && size <= nx_mem_size) {
      int got = nx_romfs_read(off, nx_mem + b.addr, (size_t)size);
      if (got > 0) {
        rs->xout[rs->nxout++] = (IpcBuffer){b.addr, (uint64_t)got, b.index};
        rs->result = 0;
        return;
      }
    }
    rs->result = 0x160a;
    return;
  }
  rs->result = 0;
}

static void fs_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
  fprintf(stderr, "[fs] %s cmd=%u type=%u data=%u special=%u handles=%u/%u\n",
          s->name, rq->cmd, rq->type, rq->data_size, rq->has_pid, rq->ncopy, rq->nmove);
  if (rq->cmd == 1) {
    uint32_t a = nx_ipc_new_session("fsrom", fsrom_handler, NULL);
    uint32_t b = nx_ipc_new_session("fsrom", fsrom_handler, NULL);
    if (a) rs->move[rs->nmove++] = a;
    if (b) rs->move[rs->nmove++] = b;
  } else if (rq->cmd == 1005 || rq->cmd == 1006 || rq->cmd == 0x3ed) {
    uint32_t h = nx_ipc_new_session("fsrom", fsrom_handler, NULL);
    if (h) rs->move[rs->nmove++] = h;
  }
  rs->result = 0;
}

/* ---------- audren:u (audio renderer) ---------- */
static void audren_renderer_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs);

/* AudioRendererManager commands: 0 OpenAudioRenderer, 1 GetWorkBufferSize (the
   rendering side is emulated: the work buffer is never written to, but the size
   must be plausible because the game allocates it and hands it back as a
   transfer memory). OpenAudioRenderer returns a session that stands in for the
   IAudioRenderer object so the SDK's proxy has something to talk to. */
static void audren_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
  fprintf(stderr, "[audren] %s cmd %u data %u special=%u handles=%u/%u\n",
          s->name, rq->cmd, rq->data_size, rq->has_pid, rq->ncopy, rq->nmove);
  switch (rq->cmd) {
    case 0: { /* OpenAudioRenderer(Out<SharedPointer<IAudioRenderer>>, param, tmem, event, u64, uid) */
      if (rq->data_size >= 0x3c) {
        uint32_t sr = 0, ch = 0, mix = 0, sink = 0;
        memcpy(&sr, rq->data + 0x00, 4);
        memcpy(&ch, rq->data + 0x18, 4);
        memcpy(&mix, rq->data + 0x1c, 4);
        memcpy(&sink, rq->data + 0x2c, 4);
        fprintf(stderr, "[audren] open sample_rate=%u voice=%u mix=%u sink=%u copy_h[0]=%#x h[1]=%#x\n",
                sr, ch, mix, sink,
                rq->ncopy > 0 ? rq->copy[0] : 0, rq->ncopy > 1 ? rq->copy[1] : 0);
      }
      uint32_t h = nx_ipc_new_session("audren:renderer", audren_renderer_handler, NULL);
      if (h) rs->move[rs->nmove++] = h;
      rs->result = 0;
      return;
    }
    case 1: { /* GetWorkBufferSize(Out<s64>, param) */
      int64_t size = 0x200000;
      ipc_out(rs, &size, sizeof size);
      rs->result = 0;
      return;
    }
    default:
      rs->result = 0;
      return;
  }
}

static void audren_renderer_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
  fprintf(stderr, "[audren] renderer cmd %u data %u special=%u handles=%u/%u bufs x%u a%u b%u w%u\n",
          rq->cmd, rq->data_size, rq->has_pid, rq->ncopy, rq->nmove,
          rq->nx, rq->na, rq->nb, rq->nw);
  if (rq->cmd == 4) { /* TEMP DEBUG: RequestUpdate(outstatus, perf, in) */
    for (unsigned k = 0; k < 3; k++) {
      const IpcBuffer *l = k == 0 ? rq->a : k == 1 ? rq->b : rq->w;
      unsigned n = k == 0 ? rq->na : k == 1 ? rq->nb : rq->nw;
      for (unsigned i = 0; i < n; i++)
        fprintf(stderr, "[audren] cmd4 %c[%u] addr=%#llx size=%#llx idx=%u\n",
                "abw"[k], i, (unsigned long long)l[i].addr,
                (unsigned long long)l[i].size, l[i].index);
    }
    for (unsigned k = 0; k < 3; k++) {
      uint64_t a = k == 0 ? (rq->na ? rq->a[0].addr : 0)
                   : k == 1 ? (rq->nb ? rq->b[0].addr : 0)
                            : (rq->nw ? rq->w[0].addr : 0);
      uint64_t sz = k == 0 ? (rq->na ? rq->a[0].size : 0)
                   : k == 1 ? (rq->nb ? rq->b[0].size : 0)
                            : (rq->nw ? rq->w[0].size : 0);
      if (a && a + 0x40 <= nx_mem_size && sz >= 0x40) {
        const uint32_t *w = (const uint32_t *)(nx_mem + a);
        fprintf(stderr, "[audren] cmd4 %c head:", "abw"[k]);
        for (unsigned i = 0; i < 0x40 / 4; i++) fprintf(stderr, " %08x", w[i]);
        fprintf(stderr, "\n");
      }
    }
    fprintf(stderr, "[audren] cmd4 data:");
    for (unsigned i = 0; i < rq->data_size; i++) fprintf(stderr, " %02x", rq->data[i]);
    fprintf(stderr, "\n");
  }
  switch (rq->cmd) {
    case 0: { int32_t v = 48000; ipc_out(rs, &v, sizeof v); break; }   /* GetSampleRate */
    case 1: { int32_t v = 480; ipc_out(rs, &v, sizeof v); break; }     /* GetSampleCount */
    case 2: { int32_t v = 24; ipc_out(rs, &v, sizeof v); break; }      /* GetMixBufferCount */
    case 3: { int32_t v = 0; ipc_out(rs, &v, sizeof v); break; }       /* GetState */
    case 7: { /* QuerySystemEvent(Out<NativeHandle>) — signalled after each update */
      uint32_t ev = (uint32_t)(uintptr_t)s->state;
      if (!ev) { ev = nx_event_create(1); s->state = (void *)(uintptr_t)ev; }
      fprintf(stderr, "[audren] QuerySystemEvent -> %#x\n", ev);
      if (ev) rs->copy[rs->ncopy++] = ev;
      break;
    }
    case 4: { /* RequestUpdate(out_status, perf, in) */
      /* The SDK validates the out-status header: each manager's parser reports
         how many status bytes it consumed, and the UpdateDataHeader must
         declare exactly that. The emulated renderer produces empty (zeroed)
         status blocks, so these are the sizes an idle renderer reports. */
      if (rq->nb > 0 && rq->b[0].addr + 0x40 <= nx_mem_size && rq->b[0].size >= 0x40) {
        uint32_t *h = (uint32_t *)(nx_mem + rq->b[0].addr);
        uint32_t revision = 0;
        if (rq->na > 0 && rq->a[0].addr + 4 <= nx_mem_size)
          memcpy(&revision, nx_mem + rq->a[0].addr, 4);
        h[0x00 / 4] = revision;  /* echo the in-parameter revision */
        h[0x04 / 4] = 0xb0;      /* behaviorOutSize */
        h[0x08 / 4] = 0x18e0;    /* memoryPoolOutSize */
        h[0x0c / 4] = 0x600;     /* voiceOutSize */
        h[0x14 / 4] = 0xe0;      /* effectOutSize */
        h[0x1c / 4] = 0x20;      /* sinkOutSize */
        h[0x20 / 4] = 0x10;      /* performanceOutSize */
        h[0x28 / 4] = 0x10;      /* splitterOutSize */
        h[0x3c / 4] = (uint32_t)rq->b[0].size;  /* totalSize */
      }
      /* The renderer has produced the frame: wake the guest's system event,
         exactly as the audio server's render thread would. */
      if (s->state) nx_event_signal((uint32_t)(uintptr_t)s->state);
      break;
    }
    case 9: { int32_t v = 0; ipc_out(rs, &v, sizeof v); break; }       /* GetRenderingTimeLimit */
    default: break;                                                    /* Start/Stop/... */
  }
  rs->result = 0;
}

/* Applet/oe application-proxy service, v0: every command succeeds and returns a
   fresh domain object id. That is the shape of the IApplicationProxy/…Getter
   commands (out SharedPointer<Proxy>); value-returning calls see 1, buffers stay
   zeroed. Commands are logged once so the typed object model can grow from the
   real traffic once the game reaches appletOE. */
static uint32_t g_applet_objects;
static void applet_stub(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
  static char seen[64][20];
  static unsigned nseen;
  char key[20];
  snprintf(key, sizeof key, "%s#%u", s->name, rq->cmd);
  int known = 0;
  for (unsigned i = 0; i < nseen; i++) if (!strcmp(seen[i], key)) { known = 1; break; }
  if (!known && nseen < 64) {
    snprintf(seen[nseen++], sizeof seen[0], "%s", key);
    fprintf(stderr, "[applet] %s cmd %u -> object %u\n", s->name, rq->cmd, g_applet_objects + 1);
  }
  uint32_t id = ++g_applet_objects;
  ipc_out(rs, &id, sizeof id);
  rs->result = 0;
}

static IpcHandler handler_for(const char *name) {
  if (!strncmp(name, "applet", 6)) return applet_stub;
  if (!strcmp(name, "sm:")) return sm_handler;
  if (!strcmp(name, "set") || !strcmp(name, "set:sys")) return set_handler;
  if (!strcmp(name, "fsp-srv") || !strncmp(name, "fs:", 3)) return fs_handler;
  if (!strcmp(name, "lm")) return lm_handler;
  if (!strcmp(name, "apm")) return apm_handler;
  if (!strcmp(name, "appletOE")) return applet_handler;
  if (!strcmp(name, "aoc:u")) return aoc_handler;
  if (!strcmp(name, "pctl") || !strncmp(name, "pctl:", 5)) return pctl_handler;
  if (!strncmp(name, "audren", 6)) return audren_handler;
  return generic_handler;
}

static void sm_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
  switch (rq->cmd) {
    case 0:  /* Initialize / RegisterClient */
      fprintf(stderr, "[ipc] sm: Initialize\n");
      rs->result = 0; return;
    case 1: { /* GetServiceHandle(name) */
      char name[9] = {0};
      const void *p = ipc_arg(rq, 0, 8);
      if (p) memcpy(name, p, 8);
      fprintf(stderr, "[ipc] sm: GetServiceHandle(\"%s\")\n", name);
      uint32_t h = nx_ipc_new_session(name, handler_for(name), NULL);
      if (h) { rs->move[rs->nmove++] = h; rs->result = 0; }
      else rs->result = 0xe01;
      return;
    }
    case 2: case 3: case 4:
      rs->result = 0; return;
    default:
      fprintf(stderr, "[ipc] sm: cmd %u (generic success)\n", rq->cmd);
      rs->result = 0; return;
  }
  (void)s;
}

/* ---------- control requests ---------- */
static void control(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
  /* cmif control commands: 0 ConvertSessionToDomain, 1 DuplicateSession,
     2 QueryPointerBufferSize, 3 CloneCurrentObject, 4 CloneCurrentObjectEx. */
  switch (rq->cmd) {
    case 0: { /* ConvertSessionToDomain(out object id) */
      uint32_t obj = 1;
      s->domain = 1;
      ipc_out(rs, &obj, sizeof obj);
      return;
    }
    case 2: { uint16_t n = POINTER_BUFFER_SIZE; ipc_out(rs, &n, sizeof n); return; }
    case 1: case 3: case 4: {
      uint32_t h = session_clone(s);
      if (h) rs->move[rs->nmove++] = h;
      return;
    }
    default:
      fprintf(stderr, "[ipc] %s control cmd %u (generic success)\n", s->name, rq->cmd);
      rs->result = 0;
  }
}

static void dispatch(IpcSession *s, uint32_t *m) {
  IpcRequest rq; const uint32_t *words; unsigned ndata;
  parse(m, &rq, &words, &ndata);
  IpcResponse rs;
  memset(&rs, 0, sizeof rs);
  if (rq.type == T_CLOSE || rq.type == T_TIPC_CLOSE) return;
  int tipc = rq.type >= T_TIPC_BASE;
  int ctx = 0;
  const uint8_t *bytes = (const uint8_t *)words, *end = bytes + ndata * 4;
  if (tipc) {
    rq.cmd = rq.type - T_TIPC_BASE;
    rq.data = bytes;
    rq.data_size = (uint32_t)(end - bytes);
  } else if (rq.type == T_REQUEST || rq.type == T_REQUEST_CTX ||
             rq.type == T_CONTROL || rq.type == T_CONTROL_CTX) {
    const uint8_t *aligned = (const uint8_t *)m + (((bytes - (const uint8_t *)m) + 15) & ~15u);
    const uint8_t *payload = aligned;
    /* A domain session prefixes every request with a 16-byte domain header:
       {u8 type, u8 objects, u16 size, u32 object, u32, u32 token}. Type 2 closes
       a domain object (no CMIF body follows). */
    if (s->domain && (rq.type == T_REQUEST || rq.type == T_REQUEST_CTX) && aligned + 16 <= end) {
      if (aligned[0] == 2) { memset(m, 0, 16); return; }
      payload = aligned + 16;
    }
    while (payload + 16 <= end && *(const uint32_t *)payload != CMIF_IN_MAGIC) payload += 16;
    ctx = payload > aligned;
    uint32_t h[4];
    if (payload + 16 <= end) memcpy(h, payload, 16); else memset(h, 0, sizeof h);
    if (h[0] != CMIF_IN_MAGIC) {
      fprintf(stderr, "[ipc] %s bad CMIF magic %#x type=%u words_off=%td ndata=%u m:", s->name, h[0], rq.type, bytes - (const uint8_t *)m, ndata);
      for (unsigned z = 0; z < 16; z++) fprintf(stderr, " %08x", m[z]);
      fputc('\n', stderr);
      abort();
    }
    rq.cmd = h[2];
    rq.data = payload + 16;
    rq.data_size = payload + 16 <= end ? (uint32_t)(end - payload - 16) : 0;
  } else {
    fprintf(stderr, "[ipc] %s unsupported message type %u\n", s->name, rq.type);
    abort();
  }
  if (!strcmp(s->name, "fsp-srv") || !strncmp(s->name, "fs:", 3) || !strncmp(s->name, "fsrom", 5)) {
    fprintf(stderr, "[ipc] raw fs:");
    for (unsigned z = 0; z < 24; z++) fprintf(stderr, " %08x", m[z]);
    fputc('\n', stderr);
  }
  if (!strcmp(s->name, "appletOE")) {
    fprintf(stderr, "[ipc] raw appletOE:");
    for (unsigned z = 0; z < 24; z++) fprintf(stderr, " %08x", m[z]);
    fputc('\n', stderr);
  }
  if (g_trace_requests++ < 128)
    fprintf(stderr, "[ipc] %s type=%u cmd=%u data=%u special=%u handles=%u/%u\n",
            s->name, rq.type, rq.cmd, rq.data_size, rq.has_pid, rq.ncopy, rq.nmove);
  if (rq.type == T_CONTROL || rq.type == T_CONTROL_CTX) control(s, &rq, &rs);
  else s->handler(s, &rq, &rs);
  respond(m, tipc, ctx, &rs);
}

/* ---------- SVCs ---------- */
int nx_ipc_svc(void *ctxp, uint32_t num, uint64_t *r) {
  Ctx *c = ctxp;
  switch (num) {
    case 0x1f: {
      char name[13] = {0};
      const void *p = ipc_guest(r[1], 12);
      if (p) memcpy(name, p, 12);
      fprintf(stderr, "[ipc] ConnectToNamedPort(\"%s\")\n", name);
      uint32_t h = nx_ipc_new_session(name, handler_for(name), NULL);
      r[0] = h ? 0 : 0xe01; r[1] = h; return 1;
    }
    case 0x21: case 0x22: {
      uint32_t h = (uint32_t)(num == 0x21 ? r[0] : r[2]);
      IpcSession *s = nx_ipc_handle_get(h, 1);
      if (!s) { fprintf(stderr, "[ipc] bad session handle %#x\n", h); r[0] = 0xe401; return 1; }
      uint32_t *m = num == 0x21 ? (uint32_t *)ipc_guest(c->tpidrro_el0, IPC_MSG_BYTES)
                                : (uint32_t *)ipc_guest(r[0], IPC_MSG_BYTES);
      if (!m) { fprintf(stderr, "[ipc] bad message buffer tls=%#llx\n", (unsigned long long)c->tpidrro_el0); r[0] = 0xe401; return 1; }
      dispatch(s, m);
      r[0] = 0; return 1;
    }
    case 0x15: /* CreateTransferMemory */
      r[0] = 0; r[1] = nx_ipc_new_session("tmem", generic_handler, NULL); return 1;
    case 0x16: /* CloseHandle */
      session_close((uint32_t)r[0]); r[0] = 0; return 1;
    default:
      return 0;
  }
}

void nx_ipc_init(void) {
  nx_ipc_new_session("sm:", sm_handler, NULL);
  fprintf(stderr, "[ipc] server ready (sm:)\n");
}
