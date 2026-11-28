// Single-thread native fixture identity and optional bring-up probe storage.
// Production wasm provides these in main_wasm.c; fixtures do not link it.
#include <stdint.h>
uint32_t nx_host_tid(void) { return 1; }
int nx_is_boot_thread(void) { return 1; }
unsigned long nx_gate_hits, nx_gate_2b0, nx_gate_2b1, nx_gate_n;
uint64_t nx_gate_sm, nx_gate_scene, nx_gate_step;
unsigned long nx_gate_in, nx_latch1, nx_latch2;
uint64_t nx_l1a, nx_l2a, nx_app_scene;
uint64_t nx_w_tbg, nx_w_dyn, nx_w_scene, nx_w_wrap, nx_w_q, nx_w_lp, nx_w_d8;
uint64_t nx_w_ev, nx_dlg_tgt, nx_dlg_this, nx_w_itm, nx_w_gate, nx_w_tgs;
uint64_t nx_w_node, nx_w_node2, nx_w_req, nx_w_smobj, nx_w_stl[8];
int nx_w_dynn, nx_w_scenen, nx_w_wrapn, nx_w_qn, nx_w_lpn, nx_w_d8n, nx_w_g12n;
int nx_w_evn, nx_w_itmn, nx_w_gaten, nx_w_tgpn, nx_w_tgsn, nx_w_fsn;
int nx_w_noden, nx_w_node2n, nx_w_rqn, nx_w_tgn, nx_w_stn;
