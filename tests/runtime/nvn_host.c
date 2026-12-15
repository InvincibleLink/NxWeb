// The standalone NVN sanitizer fixtures link the production watch
// callbacks but omit main_wasm.c. Supply only its optional watch cells.
// Keeping one definition avoids drifting per-fixture host state.
#include <stdint.h>

uint64_t nx_w_narr;
int nx_w_narrn;
