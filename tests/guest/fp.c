// Scalar floating-point fixture.
float fadd_s(float a, float b) { return a + b; }
double fadd_d(double a, double b) { return a + b; }
float fmul_s(float a, float b) { return a * b; }
float fsub_s(float a, float b) { return a - b; }
double ddiv(double a, double b) { return a / b; }
int f2i(float x) { return (int)x; }
unsigned f2u(float x) { return (unsigned)x; }
float i2f(int x) { return (float)x; }
double l2d(long x) { return (double)x; }
int flt(float a, float b) { return a < b; }
int feq(double a, double b) { return a == b; }
float fsq(float x) { return __builtin_sqrtf(x); }
double fabs_d(double x) { return __builtin_fabs(x); }
float fneg_s(float x) { return -x; }
float fmin_s(float a, float b) { return a < b ? a : b; }
double fmax_d(double a, double b) { return a > b ? a : b; }
float fsel(float a, float b, int c) { return c ? a : b; }
float f32_round(float x) { return __builtin_floorf(x); }
