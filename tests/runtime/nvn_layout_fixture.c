#include "nvn_layout.h"
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
  if (argc != 11) return 2;
  NxNvnLayoutDesc d = {
    strtoul(argv[1],0,0), strtoul(argv[2],0,0), strtoul(argv[3],0,0), strtoul(argv[4],0,0),
    strtoul(argv[5],0,0), strtoul(argv[6],0,0), strtoul(argv[7],0,0), strtoul(argv[8],0,0),
    strtoul(argv[9],0,0), strtoul(argv[10],0,0)};
  NxNvnLayout layout = nx_nvn_layout(d);
  printf("[%llu,%llu,%u,%u]\n", (unsigned long long)layout.size,
         (unsigned long long)layout.layer_size, layout.align, layout.bpb);
}
