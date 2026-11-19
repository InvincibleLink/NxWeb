// Integer/control-flow fixture for the lifter. No libc calls.
long add3(long a, long b, long c) { return a + b + c; }

int mulsub(int a, int b, int c) { return c - a * b; }

unsigned divu(unsigned a, unsigned b) { return b ? a / b : 0; }

int divs(int a, int b) { return b ? a / b : 0; }

long loop_sum(long n) {
  long s = 0;
  for (long i = 0; i < n; i++) s += i;
  return s;
}

int cond(int a, int b) {
  if (a < b) return b - a;
  return a - b;
}

long memtest(long *p, long v) {
  p[0] = v;
  p[1] = v + 1;
  return p[0] + p[1];
}

unsigned shift_mix(unsigned x) {
  return ((x << 3) ^ (x >> 5)) + (x & 0xff);
}

long ubfx_test(unsigned long x) { return (x >> 8) & 0xffff; }

long sel(int a, int b) { return a > b ? (long)a * 3 : (long)b + 7; }

long bytes(const unsigned char *p) { return p[0] + p[2] * 256; }

void store32(unsigned *p, unsigned v) { p[1] = v ^ 0xdeadbeefu; }
