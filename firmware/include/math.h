/* SPDX-License-Identifier: GPL-3.0-only */
/* ACID-1 on the FM-1: the core's <math.h>. The FM-1 links no libm and its FPU is single precision only, so the
 * core's maths calls go to X0X's fastmath.h (rel. error ~1e-6, checked against libm there). The desktop and
 * browser builds use their own libm; the difference is far below hearing. */
#ifndef ACID1_FM1_MATH_H
#define ACID1_FM1_MATH_H
#include "fastmath.h"
static inline float fabsf(float x) { return fm_fabsf(x); }
static inline float floorf(float x) { return fm_floorf(x); }
static inline float expf(float x) { return fm_expf(x); }
static inline float exp2f(float x) { return fm_exp2f(x); }
static inline float logf(float x) { return fm_logf(x); }
static inline float log2f(float x) { return fm_log2f(x); }
static inline float log1pf(float x)               /* only at set-up; ln(1 + x), accurate for small x too */
{
    float u = 1.f + x;
    if (u == 1.f) return x;
    return fm_logf(u) * (x / (u - 1.f));
}
static inline float powf(float x, float y) { return fm_powf(x, y); }
static inline float sinf(float x) { return fm_sinf(x); }
static inline float cosf(float x) { return fm_cosf(x); }
static inline float tanf(float x) { return fm_tanf(x); }
static inline float tanhf(float x) { return fm_tanhf(x); }
static inline float coshf(float x) { float e = fm_expf(x); return 0.5f * (e + 1.f / e); }
static inline float sqrtf(float x) { return fm_sqrtf(x); }
#endif
