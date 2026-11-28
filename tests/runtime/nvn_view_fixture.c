#include "nvn_view.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
  uint8_t view[16] = {0};
  uint32_t saved[6][24] = {{0}};
  for (unsigned i = 0; i < 6; i++) {
    memset(view, 0, sizeof view);
    nx_nvn_view_levels(view, 2, 1);
    nx_nvn_view_layers(view, i, 1);
    view[0] |= 4 | 8 | 16; view[1] = 8;
    nx_nvn_view_u16(view, 4, 0x3f);
    view[10] = 5; view[11] = 4; view[12] = 3; view[13] = 2;
    assert(view[2] == 2 && view[3] == 1 && view[4] == 0x3f);
    nx_nvn_view_words(view, saved[i]);
  }
  nx_nvn_view_layers(view, 1025, 1);
  uint8_t copy[16]; memcpy(copy, view, sizeof copy);
  copy[14] = 0x76; copy[15] = 0x83; // reserved bytes are not view state
  assert(nx_nvn_view_equal(view, copy));
  nx_nvn_view_layers(copy, 1024, 1); assert(!nx_nvn_view_equal(view, copy));
  uint32_t large[24] = {0}; nx_nvn_view_words(view, large);
  assert(large[17] == 1025 && saved[5][17] == 5);
  nx_nvn_view_words(NULL, large);
  assert(large[19] == UINT32_MAX && large[20] == UINT32_MAX && large[21] == UINT32_MAX);
  printf("[");
  for (unsigned i = 0; i < 6; i++) {
    if (i) printf(",");
    printf("[");
    for (unsigned j = 15; j <= 21; j++) printf("%s%u", j == 15 ? "" : ",", saved[i][j]);
    printf("]");
  }
  puts("]");
}
