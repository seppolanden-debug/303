/* SPDX-License-Identifier: GPL-3.0-only */
/* The few maths functions ACID-1's core uses, for the WebAssembly build (no C library there). */
#ifndef ACID1_WASM_MATH_H
#define ACID1_WASM_MATH_H
float expf(float), exp2f(float), logf(float), log2f(float), log1pf(float), powf(float, float);
float sinf(float), cosf(float), tanf(float), tanhf(float), coshf(float);
static inline float fabsf(float x) { return __builtin_fabsf(x); }
static inline double fabs(double x) { return __builtin_fabs(x); }
static inline float sqrtf(float x) { return __builtin_sqrtf(x); }
static inline float floorf(float x) { return __builtin_floorf(x); }
#endif
