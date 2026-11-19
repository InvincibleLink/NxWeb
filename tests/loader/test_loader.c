#include "cpu.h"
#include "loader.h"
#include <stdio.h>

int main(int argc, char **argv) {
  const char *data = argc > 1 ? argv[1] : "data/botw160";
  if (nx_mem_init(128ull << 20) != 0) { fprintf(stderr, "memory\n"); return 1; }
  int rc = nx_loader_init(data);
  if (rc != 0) { fprintf(stderr, "loader failed: %d\n", rc); return 2; }
  nx_loader_report();
  printf("entry=%#llx\n", (unsigned long long)nx_loader.entry_address);
  printf("main_base=%#llx sdk_base=%#llx subsdk0_base=%#llx\n",
         (unsigned long long)nx_module_base("main"),
         (unsigned long long)nx_module_base("sdk"),
         (unsigned long long)nx_module_base("subsdk0"));
  printf("nnMain=%#llx\n", (unsigned long long)nx_symbol_addr("nnMain"));
  return 0;
}
