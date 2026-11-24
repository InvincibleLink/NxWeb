// In-process Horizon IPC: HIPC framing with CMIF/TIPC payloads.
// Framing follows the public HIPC/CMIF/TIPC description (libnx sf/hipc.h, cmif.h,
// tipc.h, ISC) and MacNativeGames' MIT runtime/ipc.c. Guest pointers are identity
// mapped into nx_mem for the compact layout.
#pragma once

#include <stdint.h>
#include <stddef.h>

#define IPC_MAX_BUF 8
#define IPC_MSG_BYTES 0x100

typedef struct { uint64_t addr, size; unsigned index; } IpcBuffer;

typedef struct {
  unsigned type, cmd;
  int has_pid; uint64_t pid;
  uint32_t copy[8], move[8]; unsigned ncopy, nmove;
  IpcBuffer x[IPC_MAX_BUF], a[IPC_MAX_BUF], b[IPC_MAX_BUF], w[IPC_MAX_BUF], c[IPC_MAX_BUF];
  unsigned nx, na, nb, nw, nc;
  const uint8_t *data; uint32_t data_size;
} IpcRequest;

typedef struct {
  uint32_t result;
  uint8_t data[0x100]; uint32_t data_size;
  uint32_t copy[8], move[8]; unsigned ncopy, nmove;
  IpcBuffer xout[IPC_MAX_BUF]; unsigned nxout;
} IpcResponse;

struct IpcSession;
typedef void (*IpcHandler)(struct IpcSession *s, const IpcRequest *rq, IpcResponse *rs);
typedef struct IpcSession { char name[16]; IpcHandler handler; void *state; int domain; } IpcSession;

void nx_ipc_init(void);
int nx_ipc_svc(void *ctx, uint32_t num, uint64_t *regs);  // returns 1 when handled
uint32_t nx_ipc_new_session(const char *name, IpcHandler handler, void *state);
void *nx_ipc_handle_get(uint32_t h, int session);

/* Kernel events. Services that own a synchronous renderer (audren) hand the
   guest a native event handle and signal it from the HLE when a frame has been
   rendered; the guest's system-event waits observe it through svc 0x18. The
   handle space starts at 0x200 so it cannot collide with session handles. */
#define NX_EVENT_BASE 0x200u
uint32_t nx_event_create(int auto_clear);
void nx_event_signal(uint32_t h);
void nx_event_reset(uint32_t h);
void nx_event_close(uint32_t h);
int nx_event_known(uint32_t h);
int nx_event_signaled(uint32_t h);
/* 0 when the event was signalled, 0xEA01 on timeout. */
uint32_t nx_event_wait(uint32_t h, uint64_t timeout_ns);

/* Bring-up counters reported by the worker's periodic status line: one audio
   update per guest frame, one successful wait per frame swap. */
uint64_t nx_audren_update_count(void);
uint64_t nx_event_wait_success_count(void);

void ipc_out(IpcResponse *rs, const void *p, uint32_t n);
const void *ipc_arg(const IpcRequest *rq, uint32_t off, uint32_t n);
