// R0 spike: prove wasm SIMD, pthreads/SharedArrayBuffer and a large linear memory.
#include <emscripten.h>
#include <emscripten/heap.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__wasm_simd128__)
#include <wasm_simd128.h>
#endif

#define NTHREADS 4
#define ITERS 250000

static _Atomic uint64_t g_counter;

// Triangle authored on the wasm side and uploaded to WebGPU by the JS host.
// x, y, r, g, b, a per vertex.
static const float g_triangle[18] = {
   0.0f, -0.8f, 1.0f, 0.15f, 0.15f, 1.0f,
   0.8f,  0.6f, 0.15f, 1.0f, 0.3f,  1.0f,
  -0.8f,  0.6f, 0.2f,  0.4f, 1.0f,  1.0f,
};

EMSCRIPTEN_KEEPALIVE const float *spike_triangle_data(void) { return g_triangle; }
EMSCRIPTEN_KEEPALIVE int spike_triangle_floats(void) { return 18; }

static void *worker(void *arg) {
  (void)arg;
  for (int i = 0; i < ITERS; i++) atomic_fetch_add_explicit(&g_counter, 1, memory_order_relaxed);
  return NULL;
}

EMSCRIPTEN_KEEPALIVE
const char *spike_run(void) {
  static char out[1024];

  int simd_ok = 0;
  int l0 = 0, l1 = 0, l2 = 0, l3 = 0;
#if defined(__wasm_simd128__)
  v128_t a = wasm_i32x4_make(1, 2, 3, 4);
  v128_t b = wasm_i32x4_make(10, 20, 30, 40);
  v128_t c = wasm_i32x4_add(a, b);
  l0 = wasm_i32x4_extract_lane(c, 0);
  l1 = wasm_i32x4_extract_lane(c, 1);
  l2 = wasm_i32x4_extract_lane(c, 2);
  l3 = wasm_i32x4_extract_lane(c, 3);
  simd_ok = (l0 == 11 && l1 == 22 && l2 == 33 && l3 == 44);
#endif

  int threads_created = 0;
  int threads_ok = 0;
  unsigned long long thread_sum = 0;
#if defined(__EMSCRIPTEN_PTHREADS__)
  pthread_t t[NTHREADS];
  atomic_store_explicit(&g_counter, 0, memory_order_relaxed);
  for (int i = 0; i < NTHREADS; i++)
    if (pthread_create(&t[i], NULL, worker, NULL) == 0) threads_created++;
  for (int i = 0; i < threads_created; i++) pthread_join(t[i], NULL);
  thread_sum = atomic_load_explicit(&g_counter, memory_order_relaxed);
  threads_ok = (threads_created == NTHREADS && thread_sum == (unsigned long long)NTHREADS * ITERS);
#endif

  // Largest single allocation that still works, in MiB. BOTW's guest pool is 3250 MiB.
  size_t malloc_mb = 0;
  const size_t candidates[] = {3250, 3100, 3000, 2800, 2500, 2048, 1024};
  for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++) {
    size_t bytes = candidates[i] << 20;
    void *p = malloc(bytes);
    if (!p) continue;
    memset(p, 0x5a, bytes);  // touch every page
    volatile unsigned char *q = (volatile unsigned char *)p;
    int ok = q[0] == 0x5a && q[bytes - 1] == 0x5a;
    free(p);
    if (ok) { malloc_mb = candidates[i]; break; }
  }

  snprintf(out, sizeof out,
           "{"
           "\"simd_ok\":%d,\"lanes\":[%d,%d,%d,%d],"
           "\"threads_ok\":%d,\"threads_created\":%d,\"thread_sum\":%llu,"
           "\"malloc_mb\":%zu,"
           "\"pthreads\":%d,\"shared_memory\":%d,"
           "\"heap_bytes\":%zu"
           "}",
           simd_ok, l0, l1, l2, l3,
           threads_ok, threads_created, thread_sum,
           malloc_mb,
#if defined(__EMSCRIPTEN_PTHREADS__)
           1,
#else
           0,
#endif
#if defined(__EMSCRIPTEN_SHARED_MEMORY__)
           1,
#else
           0,
#endif
           (size_t)emscripten_get_heap_size());
  return out;
}
