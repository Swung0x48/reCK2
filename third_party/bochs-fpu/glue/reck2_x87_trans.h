/* The x87 transcendental instructions, from the shared library
 * reck2_bochs_fpu. Part of reCK2 (BSD-3-Clause); the library behind this
 * header is built from Bochs files under their own licences (../README.md),
 * and reCK2 calls it only through this header.
 *
 * Each function performs one instruction as an x87 does with round to
 * nearest and every exception masked, and returns the condition codes the
 * instruction leaves (the others are 0). None of them reads the precision
 * control: the hardware gives the same results at 24, 53 and 64 bits
 * (docs/spec/x87-ops.md section 7). Operands and results are canonical
 * encodings; any other encoding gives an undefined result. */
#ifndef RECK2_X87_TRANS_H
#define RECK2_X87_TRANS_H

#include <stdint.h>

#if defined(_WIN32)
#if defined(RECK2_BOCHS_FPU_BUILD)
#define RECK2_X87_TRANS_API __declspec(dllexport)
#else
#define RECK2_X87_TRANS_API __declspec(dllimport)
#endif
#else
#define RECK2_X87_TRANS_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* An x87 register value, as reck2::x87::F80: the significand with its
 * explicit integer bit, and the sign (bit 15) above the biased exponent. */
typedef struct reck2_x87_f80 {
    uint64_t sig;
    uint16_t se;
} reck2_x87_f80;

/* The condition codes at their status-word bits. C1 after a computed result:
 * the result was rounded up. */
#define RECK2_X87_C0 0x0100
#define RECK2_X87_C1 0x0200
#define RECK2_X87_C2 0x0400
#define RECK2_X87_C3 0x4000

/* fsin, fcos. C2: |x| >= 2^63, the operand stays (*r = x). */
RECK2_X87_TRANS_API uint16_t reck2_x87_fsin(reck2_x87_f80 x, reck2_x87_f80* r);
RECK2_X87_TRANS_API uint16_t reck2_x87_fcos(reck2_x87_f80 x, reck2_x87_f80* r);

/* fsincos: ST1 = *sin, ST0 = *cos. Not the same results as fsin and fcos.
 * C2: as fsin; nothing is pushed (*sin = *cos = x). */
RECK2_X87_TRANS_API uint16_t reck2_x87_fsincos(reck2_x87_f80 x, reck2_x87_f80* sin, reck2_x87_f80* cos);

/* fptan: ST1 = *tan, ST0 = *pushed, which is 1 (the NaN when *tan is one).
 * C2: as fsin; nothing is pushed (*tan = *pushed = x). */
RECK2_X87_TRANS_API uint16_t reck2_x87_fptan(reck2_x87_f80 x, reck2_x87_f80* tan, reck2_x87_f80* pushed);

/* fpatan: the arctangent of y / x in the quadrant of (x, y); y is ST1, x is
 * ST0, the result replaces ST1 and the stack pops. */
RECK2_X87_TRANS_API uint16_t reck2_x87_fpatan(reck2_x87_f80 y, reck2_x87_f80 x, reck2_x87_f80* r);

/* fyl2x: y * log2(x); fyl2xp1: y * log2(x + 1). y is ST1, x is ST0, as fpatan. */
RECK2_X87_TRANS_API uint16_t reck2_x87_fyl2x(reck2_x87_f80 y, reck2_x87_f80 x, reck2_x87_f80* r);
RECK2_X87_TRANS_API uint16_t reck2_x87_fyl2xp1(reck2_x87_f80 y, reck2_x87_f80 x, reck2_x87_f80* r);

/* f2xm1: 2^x - 1. */
RECK2_X87_TRANS_API uint16_t reck2_x87_f2xm1(reck2_x87_f80 x, reck2_x87_f80* r);

/* fprem (quotient chopped) and fprem1 (quotient to nearest): x - q * y, x is
 * ST0, y is ST1. C2: the reduction is incomplete; otherwise C0, C3, C1 are
 * bits 2, 1, 0 of q. */
RECK2_X87_TRANS_API uint16_t reck2_x87_fprem(reck2_x87_f80 x, reck2_x87_f80 y, reck2_x87_f80* r);
RECK2_X87_TRANS_API uint16_t reck2_x87_fprem1(reck2_x87_f80 x, reck2_x87_f80 y, reck2_x87_f80* r);

/* fscale: x * 2^trunc(y), x is ST0, y is ST1. */
RECK2_X87_TRANS_API uint16_t reck2_x87_fscale(reck2_x87_f80 x, reck2_x87_f80 y, reck2_x87_f80* r);

#ifdef __cplusplus
}
#endif

#endif
