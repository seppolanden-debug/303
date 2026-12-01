/* SPDX-License-Identifier: GPL-3.0-only */
/* A small maths library for the WebAssembly build: computed in double, rounded to float, so the
 * results land within about an ulp of a desktop libm. Speed is not the point here; the core calls
 * these at the control rate and at set-up, except tanhf for the square wave. */
#include <stdint.h>
#include <stddef.h>
#include "include/math.h"
#include "include/string.h"

void *memset(void *d, int c, size_t n) { unsigned char *p = d; while (n--) *p++ = (unsigned char)c; return d; }
void *memcpy(void *d, const void *s, size_t n) { unsigned char *p = d; const unsigned char *q = s; while (n--) *p++ = *q++; return d; }
void *memmove(void *d, const void *s, size_t n)
{
    unsigned char *p = d; const unsigned char *q = s;
    if (p < q) while (n--) *p++ = *q++;
    else { p += n; q += n; while (n--) *--p = *--q; }
    return d;
}
int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *p = a, *q = b;
    for (; n; n--, p++, q++) if (*p != *q) return *p < *q ? -1 : 1;
    return 0;
}

static const double LN2 = 0.6931471805599453094;
static double d_exp(double x)
{
    if (x > 709.0) return __builtin_inf();
    if (x < -745.0) return 0.0;
    double kf = __builtin_floor(x / LN2 + 0.5);
    double r = x - kf * 0.6931471803691238 - kf * 1.9082149292705877e-10;   /* ln 2 in two parts */
    double t = 1.0, s = 1.0;
    for (int i = 1; i <= 13; i++) { t *= r / (double)i; s += t; }
    int64_t k = (int64_t)kf;
    union { double d; uint64_t u; } sc;
    if (k < -1022) { sc.u = (uint64_t)(k + 1022 + 1023) << 52; return s * sc.d * 2.2250738585072014e-308; }
    sc.u = (uint64_t)(k + 1023) << 52;
    return s * sc.d;
}
static double d_log(double x)
{
    if (!(x > 0.0)) return x == 0.0 ? -__builtin_inf() : __builtin_nan("");
    union { double d; uint64_t u; } v = { x };
    int e = (int)((v.u >> 52) & 0x7ff);
    if (e == 0) { v.d *= 18014398509481984.0; e = (int)((v.u >> 52) & 0x7ff) - 54; }   /* subnormal */
    e -= 1023;
    v.u = (v.u & 0x000fffffffffffffULL) | 0x3ff0000000000000ULL;                      /* m in [1, 2) */
    double m = v.d;
    if (m > 1.4142135623730951) { m *= 0.5; e += 1; }
    double s = (m - 1.0) / (m + 1.0), s2 = s * s, t = s, sum = 0.0;
    for (int i = 1; i <= 29; i += 2) { sum += t / (double)i; t *= s2; }
    return 2.0 * sum + (double)e * LN2;
}
static void d_sincos(double x, double *sn, double *cs)
{
    const double PIO2_1 = 1.5707963267341256, PIO2_2 = 6.077100506506192e-11;     /* pi/2 in two parts */
    double kf = __builtin_floor(x / 1.5707963267948966 + 0.5);
    double r = x - kf * PIO2_1 - kf * PIO2_2, r2 = r * r;
    double s = r, c = 1.0, ts = r, tc = 1.0;
    for (int i = 1; i <= 9; i++) {
        ts *= -r2 / (double)((2 * i) * (2 * i + 1)); s += ts;
        tc *= -r2 / (double)((2 * i - 1) * (2 * i)); c += tc;
    }
    int q = (int)((int64_t)kf & 3);
    switch (q) {
    case 0: *sn = s; *cs = c; break;
    case 1: *sn = c; *cs = -s; break;
    case 2: *sn = -s; *cs = -c; break;
    default: *sn = -c; *cs = s; break;
    }
}
float expf(float x) { return (float)d_exp(x); }
float exp2f(float x) { return (float)d_exp((double)x * LN2); }
float logf(float x) { return (float)d_log(x); }
float log2f(float x) { return (float)(d_log(x) / LN2); }
float log1pf(float x) { return (float)d_log(1.0 + (double)x); }
float powf(float a, float b) { return a == 0.f ? 0.f : (float)d_exp((double)b * d_log(a)); }
float sinf(float x) { double s, c; d_sincos(x, &s, &c); return (float)s; }
float cosf(float x) { double s, c; d_sincos(x, &s, &c); return (float)c; }
float tanf(float x) { double s, c; d_sincos(x, &s, &c); return (float)(s / c); }
float coshf(float x) { double e = d_exp(x); return (float)(0.5 * (e + 1.0 / e)); }
float tanhf(float x)
{
    double d = x;
    if (d > 20.0) return 1.f;
    if (d < -20.0) return -1.f;
    if (__builtin_fabs(d) < 1e-4) return (float)(d - d * d * d / 3.0);
    double e = d_exp(2.0 * d);
    return (float)((e - 1.0) / (e + 1.0));
}
