// The C interface of reck2_x87_trans.h over the Bochs x87 code. Written for
// reCK2 (BSD-3-Clause, ../README.md): it calls the Bochs functions and does
// what Bochs's instruction handlers (cpu/fpu/fpu_trans.cc, not imported) do
// around them, for round to nearest with every exception masked.

#include "reck2_x87_trans.h"

// The Bochs headers do not build under reCK2's warnings. They are system
// includes (CMakeLists.txt); MSVC also gets the pragma, in case a generator
// does not pass system include directories to it.
#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#include "fpu/fpu_trans.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace {

// Round to nearest, every exception masked (an unmasked underflow or overflow
// would rebias the exponent), 80-bit precision. The handlers force 80 bits for
// the eight transcendentals whatever the precision control; fprem, fprem1 and
// fscale take the caller's control word but round with a literal 80
// themselves, so for them the precision field is never read either.
softfloat_status_t status() {
    softfloat_status_t s{};
    s.softfloat_roundingMode = softfloat_round_near_even;
    s.softfloat_exceptionMasks = softfloat_all_exceptions_mask;
    s.extF80_roundingPrecision = 80;
    return s;
}

floatx80 in(reck2_x87_f80 x) {
    floatx80 v;
    v.signif = x.sig;
    v.signExp = x.se;
    return v;
}

reck2_x87_f80 out(floatx80 v) { return {v.signif, v.signExp}; }

bool is_nan(floatx80 v) { return (v.signExp & 0x7FFF) == 0x7FFF && (v.signif << 1) != 0; }

// C1 after a computed result: set when the final rounding went up.
uint16_t c1(const softfloat_status_t& s) {
    return (s.softfloat_exceptionFlags & RAISE_SW_C1) != 0 ? RECK2_X87_C1 : 0;
}

// fsin and fcos: Bochs returns -1 for |x| >= 2^63 and leaves the operand.
uint16_t sin_or_cos(int (*op)(floatx80&, softfloat_status_t&), reck2_x87_f80 x, reck2_x87_f80* r) {
    softfloat_status_t s = status();
    floatx80 a = in(x);
    if (op(a, s) == -1) {
        *r = x;
        return RECK2_X87_C2;
    }
    *r = out(a);
    return c1(s);
}

// fprem and fprem1: 0 with the quotient bits in C0, C3, C1; 1 for an
// incomplete reduction (C2); -1 for a NaN or invalid result: no quotient bits,
// C1 only from the exception flags, as in Bochs's handler.
uint16_t remainder(int (*op)(floatx80, floatx80, floatx80&, Bit64u&, softfloat_status_t*), reck2_x87_f80 x,
                   reck2_x87_f80 y, reck2_x87_f80* r) {
    softfloat_status_t s = status();
    floatx80 z;
    Bit64u q = 0;
    const int done = op(in(x), in(y), z, q, &s);
    *r = out(z);
    if (done < 0) return c1(s);
    if (done > 0) return RECK2_X87_C2;
    return static_cast<uint16_t>(((q & 4) != 0 ? RECK2_X87_C0 : 0) | ((q & 2) != 0 ? RECK2_X87_C3 : 0) |
                                 ((q & 1) != 0 ? RECK2_X87_C1 : 0));
}

}  // namespace

extern "C" {

uint16_t reck2_x87_fsin(reck2_x87_f80 x, reck2_x87_f80* r) { return sin_or_cos(fsin, x, r); }
uint16_t reck2_x87_fcos(reck2_x87_f80 x, reck2_x87_f80* r) { return sin_or_cos(fcos, x, r); }

uint16_t reck2_x87_fsincos(reck2_x87_f80 x, reck2_x87_f80* sin, reck2_x87_f80* cos) {
    softfloat_status_t s = status();
    floatx80 sn;
    floatx80 cs;
    if (fsincos(in(x), &sn, &cs, s) == -1) {
        *sin = *cos = x;
        return RECK2_X87_C2;
    }
    *sin = out(sn);
    *cos = out(cs);
    return c1(s);
}

uint16_t reck2_x87_fptan(reck2_x87_f80 x, reck2_x87_f80* tan, reck2_x87_f80* pushed) {
    softfloat_status_t s = status();
    floatx80 a = in(x);
    if (fptan(a, s) == -1) {
        *tan = *pushed = x;
        return RECK2_X87_C2;
    }
    *tan = out(a);
    *pushed = is_nan(a) ? *tan : reck2_x87_f80{0x8000000000000000, 0x3FFF};
    return c1(s);
}

uint16_t reck2_x87_fpatan(reck2_x87_f80 y, reck2_x87_f80 x, reck2_x87_f80* r) {
    softfloat_status_t s = status();
    *r = out(fpatan(in(x), in(y), s));
    return c1(s);
}

uint16_t reck2_x87_fyl2x(reck2_x87_f80 y, reck2_x87_f80 x, reck2_x87_f80* r) {
    softfloat_status_t s = status();
    *r = out(fyl2x(in(x), in(y), s));
    return c1(s);
}

uint16_t reck2_x87_fyl2xp1(reck2_x87_f80 y, reck2_x87_f80 x, reck2_x87_f80* r) {
    softfloat_status_t s = status();
    *r = out(fyl2xp1(in(x), in(y), s));
    return c1(s);
}

uint16_t reck2_x87_f2xm1(reck2_x87_f80 x, reck2_x87_f80* r) {
    softfloat_status_t s = status();
    *r = out(f2xm1(in(x), s));
    return c1(s);
}

uint16_t reck2_x87_fprem(reck2_x87_f80 x, reck2_x87_f80 y, reck2_x87_f80* r) {
    return remainder(floatx80_remainder, x, y, r);
}

uint16_t reck2_x87_fprem1(reck2_x87_f80 x, reck2_x87_f80 y, reck2_x87_f80* r) {
    return remainder(floatx80_ieee754_remainder, x, y, r);
}

uint16_t reck2_x87_fscale(reck2_x87_f80 x, reck2_x87_f80 y, reck2_x87_f80* r) {
    softfloat_status_t s = status();
    *r = out(extF80_scale(in(x), in(y), &s));
    return c1(s);
}

}  // extern "C"
