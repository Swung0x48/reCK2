// The x87 instructions of this processor against the software model, bit for bit, for every precision and rounding
// mode (docs/measurements/x87-vendors.md). GCC or Clang on x86-64.
//
//     x87_vendors [inputs per instruction and control word] [threads] [name, or a prefix ending in *]
//
// Every input is a function of the instruction, the control word and its number alone, so two machines see the same
// ones if the same compiler built both programs (GCC and Clang evaluate arguments in different orders). One line per
// instruction, control word and input class; the digests at its end are of the hardware's answers only and compare two
// processors directly.
// The model: libx87 (values by its x87_ctx_t functions, the ones reCK2 calls; exception flags by its x87_state_t
// functions) and Bochs for the transcendentals and fprem/fprem1 (called below reCK2's C interface, which has neither
// flags nor rounding modes). fxtract, fxam and C1 after a libx87 operation are modelled here, from the SDM.

#include <libx87/x87.h>

#include "fpu/fpu_trans.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using F80 = x87_float80_t;

namespace {

constexpr u64 Top = 1ull << 63, Quiet = 1ull << 62;
constexpr F80 make(unsigned se, u64 sig) { return {sig, static_cast<u16>(se)}; }
constexpr F80 Indefinite{0xC000000000000000, 0xFFFF};
bool nan(F80 x) { return (x.se & 0x7FFF) == 0x7FFF && (x.sig << 1) != 0; }
bool same(F80 a, F80 b) { return a.sig == b.sig && a.se == b.se; }

// ---- the hardware -------------------------------------------------------------------------------------------------

struct Cell {        // offsets are used by the instructions below
    u64 a; u16 ase; u16 pad0[3];     // 0   ST0
    u64 b; u16 bse; u16 pad1[3];     // 16  ST1
    u64 m;                           // 32  memory operand
    u64 r; u16 rse; u16 pad2[3];     // 40  ST0 afterwards
    u64 s; u16 sse; u16 pad3[3];     // 56  ST1 afterwards
    u64 m32, m64;                    // 72, 80  ST0 stored to 32 and 64 bits; an integer or float store's result
    u16 sw, cw;                      // 88, 90
    unsigned char eflags[4];         // 92  CF ZF PF
};
static_assert(offsetof(Cell, m) == 32 && offsetof(Cell, s) == 56 && offsetof(Cell, sw) == 88 && offsetof(Cell, eflags) == 92);

#define ONE "fldt (%0)\n\t"
#define TWO "fldt 16(%0)\n\tfldt (%0)\n\t"
#define DEEP "fldt 16(%0)\n\tfld1\n\tfldz\n\tfldt (%0)\n\t"   // the cell's ST1 in st(3), 0 and 1 between
#define DROP "fstp %%st(0)\n\tfstp %%st(0)\n\t"
#define KEEP "fsts 72(%0)\n\tfstl 80(%0)\n\tfstpt 40(%0)\n\t"   // ST0
#define KEEP2 KEEP "fstpt 56(%0)\n\t"                           // ST0, ST1
#define HW(load, instruction, keep) \
    [](Cell* c) { __asm__ volatile("fninit\n\tfldcw 90(%0)\n\t" load instruction "\n\tfnstsw 88(%0)\n\t" keep "fninit" \
                                   : : "r"(c) : "memory", "cc"); }

// ---- the model ----------------------------------------------------------------------------------------------------

constexpr unsigned C0 = 0x100, C1 = 0x200, C2 = 0x400, C3 = 0x4000, CC = C0 | C1 | C2 | C3;
struct Want {
    F80 r{}, s{};            // ST0 and ST1 afterwards; a float or integer store: its bits, the sign apart
    unsigned flags = 0;      // the six exceptions
    unsigned cc = 0;
    unsigned eflags = 0;
};
struct Mode {
    x87_ctx_t ctx;
    softfloat_status_t bochs() const {
        softfloat_status_t s{};
        s.softfloat_roundingMode = ctx.round;
        s.softfloat_exceptionMasks = softfloat_all_exceptions_mask;
        s.extF80_roundingPrecision = 80;   // as Bochs's handlers: these instructions ignore the precision control
        return s;
    }
    x87_state_t state() const {
        x87_state_t s;
        x87_state_init(&s, static_cast<x87_prec_t>(ctx.prec), static_cast<x87_round_t>(ctx.round));
        return s;
    }
};
F80 arg(const Cell& c, int k) { return k == 0 ? make(c.ase, c.a) : make(c.bse, c.b); }

// A memory operand of an operation: exact, but a signalling NaN stays one (include/reck2/x87/ops.hpp, arg_f32).
enum Mem { None, M32, M64, I16, I32, I64 };
F80 mem(const Cell& c, Mem k, unsigned& denormal) {
    if (k == M32) {
        const u32 v = static_cast<u32>(c.m);
        F80 x = x87_from_f32(std::bit_cast<float>(v));
        if ((v & 0x7FC00000) == 0x7F800000 && (v & 0x3FFFFF) != 0) x.sig &= ~Quiet;
        if ((v & 0x7F800000) == 0 && (v & 0x7FFFFF) != 0) denormal = X87_EXC_DENORMAL;
        return x;
    }
    if (k == M64) {
        F80 x = x87_from_f64(std::bit_cast<double>(c.m));
        if ((c.m >> 51 & 0xFFF) == 0xFFE && (c.m << 13) != 0) x.sig &= ~Quiet;
        if ((c.m >> 52 & 0x7FF) == 0 && (c.m << 12) != 0) denormal = X87_EXC_DENORMAL;
        return x;
    }
    return x87_from_i64(k == I16 ? static_cast<std::int16_t>(c.m) : k == I32 ? static_cast<std::int32_t>(c.m) : static_cast<std::int64_t>(c.m));
}

enum Arith { Add, Sub, SubR, Mul, Div, DivR };
// ST0 op y, where y is ST1 or memory; into: 0 ST0, 1 ST1 (ST0 stays), 2 ST1 and pop.
template <Arith K, Mem M, int Into> Want arith(const Mode& m, const Cell& c) {
    Want w;
    unsigned denormal = 0;
    const F80 a = arg(c, 0), y = M == None ? arg(c, 1) : mem(c, M, denormal);
    x87_state_t st = m.state();
    F80 r;
    switch (K) {
        case Add: r = x87_add(m.ctx, a, y); x87_state_add(&st, a, y); break;
        case Sub: r = x87_sub(m.ctx, a, y); x87_state_sub(&st, a, y); break;
        case SubR: r = x87_sub(m.ctx, y, a); x87_state_sub(&st, y, a); break;
        case Mul: r = x87_mul(m.ctx, a, y); x87_state_mul(&st, a, y); break;
        case Div: r = x87_div(m.ctx, a, y); x87_state_div(&st, a, y); break;
        case DivR: r = x87_div(m.ctx, y, a); x87_state_div(&st, y, a); break;
    }
    w.flags = x87_state_get_exceptions(&st);
    // A denormal memory operand is normal in the register: its flag, unless a NaN, an invalid operation or a
    // division by zero answered first.
    if (denormal != 0 && !nan(r) && (w.flags & (X87_EXC_INVALID | X87_EXC_DIVBYZERO)) == 0) w.flags |= denormal;
    w.r = Into == 1 ? a : r;
    w.s = Into == 0 ? arg(c, 1) : Into == 1 ? r : F80{};
    return w;
}
template <Arith K> Want itself(const Mode& m, const Cell& c) {   // ST0 op ST0
    Cell twice = c;
    twice.b = c.a, twice.bse = c.ase;
    Want w = arith<K, None, 0>(m, twice);
    w.s = arg(c, 1);
    return w;
}
enum Unary { Sqrt, Abs, Chs, Rndint, Extract };
template <Unary K> Want unary(const Mode& m, const Cell& c) {
    Want w;
    const F80 a = arg(c, 0);
    x87_state_t st = m.state();
    if (K == Sqrt) w.r = x87_sqrt(m.ctx, a), x87_state_sqrt(&st, a);
    if (K == Abs) w.r = x87_abs(a);
    if (K == Chs) w.r = x87_neg(a);
    if (K == Rndint) w.r = x87_round_int(m.ctx, a), x87_state_round_int(&st, a);
    w.flags = x87_state_get_exceptions(&st);
    if (K == Extract) {   // ST1 the exponent, ST0 the significand
        const int e = a.se & 0x7FFF;
        if (e != 0 && a.sig < Top) return {Indefinite, Indefinite, X87_EXC_INVALID, 0, 0};
        if (nan(a)) return {make(a.se, a.sig | Quiet), make(a.se, a.sig | Quiet), (a.sig & Quiet) ? 0u : X87_EXC_INVALID, 0, 0};
        if (e == 0x7FFF) return {a, make(0x7FFF, Top), 0, 0, 0};
        if (a.sig == 0) return {a, make(0xFFFF, Top), X87_EXC_DIVBYZERO, 0, 0};
        const int up = std::countl_zero(a.sig);
        w.r = make((a.se & 0x8000) | 0x3FFF, a.sig << up);
        w.s = x87_from_i32((e == 0 ? 1 : e) - 0x3FFF - up);
        w.flags = e == 0 ? static_cast<unsigned>(X87_EXC_DENORMAL) : 0u;
    }
    return w;
}
Want scale(const Mode& m, const Cell& c) {
    x87_state_t st = m.state();
    Want w;
    w.r = x87_scale(m.ctx, arg(c, 0), arg(c, 1));
    w.s = arg(c, 1);
    x87_state_scale(&st, arg(c, 0), arg(c, 1));
    w.flags = x87_state_get_exceptions(&st);
    return w;
}
template <bool Pop> Want copy(const Mode&, const Cell& c) { return {arg(c, 0), Pop ? F80{} : arg(c, 0), 0, 0, 0}; }
Want exchange(const Mode&, const Cell& c) { return {arg(c, 1), arg(c, 0), 0, 0, 0}; }
Want drop(const Mode&, const Cell& c) { return {arg(c, 1), {}, 0, 0, 0}; }
Want duplicate(const Mode&, const Cell& c) { return {arg(c, 1), arg(c, 0), 0, 0, 0}; }
Want load80(const Mode&, const Cell& c) { return {arg(c, 0), {}, 0, 0, 0}; }
template <Mem M> Want load(const Mode& m, const Cell& c) {
    Want w;
    x87_state_t st = m.state();
    if (M == M32) w.r = x87_from_f32(std::bit_cast<float>(static_cast<u32>(c.m))), x87_state_load_f32(&st, std::bit_cast<float>(static_cast<u32>(c.m)));
    else if (M == M64) w.r = x87_from_f64(std::bit_cast<double>(c.m)), x87_state_load_f64(&st, std::bit_cast<double>(c.m));
    else { unsigned none = 0; w.r = mem(c, M, none); }
    w.flags = x87_state_get_exceptions(&st);
    return w;
}
F80 parts(u64 bits, int width) { return make(static_cast<unsigned>(bits >> (width - 1) & 1) << 15, bits & ((1ull << (width - 1)) - 1)); }
F80 integer(std::int64_t v) { return make(v < 0 ? 0x8000 : 0, v < 0 ? 0 - static_cast<u64>(v) : static_cast<u64>(v)); }
template <Mem M> Want store(const Mode& m, const Cell& c) {
    Want w;
    const F80 a = arg(c, 0);
    x87_state_t st = m.state();
    if (M == M32) w.r = parts(std::bit_cast<u32>(x87_to_f32(m.ctx, a)), 32), x87_state_store_f32(&st, a);
    if (M == M64) w.r = parts(std::bit_cast<u64>(x87_to_f64(m.ctx, a)), 64), x87_state_store_f64(&st, a);
    w.flags = x87_state_get_exceptions(&st);
    if (M >= I16) {   // src/x87/ops.cpp, to_integer, in any rounding mode
        const int bits = M == I16 ? 16 : M == I32 ? 32 : 64;
        const F80 x = x87_round_int(m.ctx, a);
        const int e = (x.se & 0x7FFF) - 0x3FFF;
        x87_state_round_int(&st, a);
        w.flags = x87_state_get_exceptions(&st) & X87_EXC_INEXACT;
        if ((a.se & 0x7FFF) != 0 && a.sig < Top) return {make(0x8000, 1ull << (bits - 1)), {}, X87_EXC_INVALID, 0, 0};
        if (e >= bits - 1) {
            w.r = make(0x8000, 1ull << (bits - 1));
            if (e != bits - 1 || x.se < 0x8000 || x.sig != Top) w.flags = X87_EXC_INVALID;
        } else if (e >= 0) {
            w.r = make(x.se & 0x8000, x.sig >> (63 - e));
        }
        if (w.r.sig == 0) w.r.se = 0;
    }
    return w;
}
template <bool Quieter, Mem M, bool Eflags> Want compare(const Mode& m, const Cell& c) {
    Want w;
    unsigned denormal = 0;
    x87_state_t st = m.state();
    const F80 y = M == None ? arg(c, 1) : mem(c, M, denormal);
    const x87_rel_t r = x87_compare(arg(c, 0), y);
    x87_state_compare(&st, arg(c, 0), y, Quieter);
    w.flags = x87_state_get_exceptions(&st) | (r == X87_UNORDERED ? 0 : denormal);
    const unsigned n = r == X87_LESS ? 1u : r == X87_EQUAL ? 2u : r == X87_GREATER ? 0u : 7u;   // CF ZF PF
    if (Eflags) w.eflags = n;
    else w.cc = ((n & 1) ? C0 : 0) | ((n & 2) ? C3 : 0) | ((n & 4) ? C2 : 0);
    return w;
}
Want test_zero(const Mode& m, const Cell& c) {
    Cell z = c;
    z.b = z.bse = 0;
    return compare<false, None, false>(m, z);
}
Want examine(const Mode&, const Cell& c) {
    const F80 a = arg(c, 0);
    const int e = a.se & 0x7FFF;
    const unsigned k = e != 0 && a.sig < Top ? 0 : nan(a) ? C0 : e == 0x7FFF ? C2 | C0 : a.sig == 0 ? C3 : e == 0 ? C3 | C2 : C2;
    return {{}, {}, 0, k | (a.se & 0x8000 ? C1 : 0), 0};
}
enum Constant { One, Zero, Pi, L2e, L2t, Lg2, Ln2 };
template <Constant K> Want constant(const Mode& m, const Cell&) {
    const x87_ctx_t x = x87_ctx_make(X87_PREC_64, static_cast<x87_round_t>(m.ctx.round));
    return {K == One ? make(0x3FFF, Top) : K == Zero ? F80{} : K == Pi ? x87_pi(x) : K == L2e ? x87_log2e(x) : K == L2t ? x87_l2t(x)
            : K == Lg2 ? x87_lg2(x) : x87_ln2(x), {}, 0, 0, 0};
}

floatx80 to(F80 x) { floatx80 v; v.signif = x.sig; v.signExp = x.se; return v; }
F80 from(floatx80 v) { return {v.signif, v.signExp}; }
enum Trans { Sin, Cos, SinCos, Tan, Atan, Yl2x, Yl2xp1, F2xm1, Prem, Prem1 };
template <Trans K> Want trans(const Mode& m, const Cell& c) {
    softfloat_status_t s = m.bochs();
    const floatx80 a = to(arg(c, 0)), b = to(arg(c, 1));
    floatx80 r = a, t = to(Indefinite);
    int done = 0;
    Bit64u q = 0;
    if (K == Sin) done = fsin(r, s);
    if (K == Cos) done = fcos(r, s);
    if (K == SinCos) done = fsincos(a, &t, &r, s);
    if (K == Tan) {
        done = fptan(r, s);
        if (done != -1) t = r, r = nan(from(t)) ? t : to(make(0x3FFF, Top));
    }
    if (K <= Tan && done == -1) r = a, t = to(Indefinite);
    if (K == Atan) r = fpatan(a, b, s);
    if (K == Yl2x) r = fyl2x(a, b, s);
    if (K == Yl2xp1) r = fyl2xp1(a, b, s);
    if (K == F2xm1) r = f2xm1(a, s);
    if (K == Prem) done = floatx80_remainder(a, b, r, q, &s);
    if (K == Prem1) done = floatx80_ieee754_remainder(a, b, r, q, &s);
    Want w;
    w.r = from(r);
    w.s = K == SinCos || K == Tan ? from(t) : K >= Prem ? arg(c, 1) : F80{};
    w.flags = static_cast<unsigned>(s.softfloat_exceptionFlags) & 0x3F;
    if (K <= Tan && done == -1) w.cc = C2;
    else if (K >= Prem && done > 0) w.cc = C2;
    else if (K >= Prem && done == 0) w.cc = (q & 4 ? C0 : 0) | (q & 2 ? C3 : 0) | (q & 1 ? C1 : 0);
    else w.cc = s.softfloat_exceptionFlags & RAISE_SW_C1 ? C1 : 0;
    return w;
}

// ---- the inputs ---------------------------------------------------------------------------------------------------

struct Rng {
    u64 s;
    u64 next() {
        u64 z = (s += 0x9E3779B97F4A7C15);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EB;
        return z ^ (z >> 31);
    }
    unsigned below(unsigned n) { return static_cast<unsigned>((next() >> 32) * n >> 32); }
    int range(int lo, int hi) { return lo + static_cast<int>(below(static_cast<unsigned>(hi - lo + 1))); }
};
u64 topbits(u64 v, int k) { return k >= 64 ? v : v & ~(~0ull >> k); }
// A significand: full, short, or k bits and then exactly one half, one unit below or above it.
u64 significand(Rng& g) {
    const u64 v = g.next() | Top;
    const unsigned how = g.below(8);
    if (how < 3) return v;
    static constexpr int Widths[] = {24, 53, 11, 0};
    int k = Widths[g.below(4)];
    if (k == 0) k = g.range(1, 63);
    if (how < 5) return topbits(v, k);
    return (topbits(v, k) | Top >> k) + static_cast<u64>(static_cast<std::int64_t>(g.below(3)) - 1);
}
F80 at(Rng& g, int e) {   // |x| in [2^e, 2^(e+1)), denormal below the range
    const unsigned sign = static_cast<unsigned>(g.next() >> 63) << 15;
    const u64 sig = significand(g);
    e += 0x3FFF;
    if (e >= 0x7FFF) return make(sign | 0x7FFE, sig);
    if (e > 0) return make(sign | static_cast<unsigned>(e), sig);
    return make(sign, e < -62 ? g.next() & 3 : sig >> (1 - e));
}
constexpr F80 Special[] = {
    {0, 0}, {Top, 0x3FFF}, {Top, 0x7FFF},                                                     // 0 1 inf
    {1, 0}, {Top - 1, 0}, {1ull << 62, 0}, {Top, 1}, {~0ull, 1}, {~0ull, 0x7FFE},             // denormals, least, greatest
    {Top | 1, 0x7FFF}, {Top | Quiet, 0x7FFF}, {Top | Quiet | 1, 0x7FFF}, {Top | Quiet >> 1, 0x7FFF}, {~0ull, 0x7FFF},   // NaNs
    {Top | 0x12345 << 11, 0x7FFF}, {Top | Quiet | 0x12345 << 11, 0x7FFF}, {~0ull ^ Quiet, 0x7FFF},
    {Top, 0x3FFE}, {Top, 0x4000}, {~0ull, 0x3FFE}, {Top | 1, 0x3FFF}, {0xC000000000000000, 0x3FFF}, {0xC000000000000000, 0x4000},
    {0xC90FDAA22168C234, 0x3FFF}, {0xC90FDAA22168C235, 0x4000}, {0xC90FDAA22168C235, 0x3FFE}, {0xB17217F7D1CF79AC, 0x3FFE},
    {0xB504F333F9DE6484, 0x3FFF}, {0x95F619980C4336F7, 0x3FFD}, {0xD413CCCFE7799211, 0x3FFD}, // sqrt 2, the ends of fyl2xp1
    {Top, 0x3FFF + 63}, {~0ull, 0x3FFF + 62}, {Top, 0x3FFF - 68}, {Top, 0x3FFF + 31}, {Top, 0x3FFF + 15},
    {Top, 0x3FFF - 126}, {Top, 0x3FFF - 149}, {Top, 0x3FFF - 150}, {Top | 1, 0x3FFF - 150}, {0xFFFFFF0000000000, 0x3FFF + 127}, {0xFFFFFF8000000000, 0x3FFF + 127},
    {Top, 0x3FFF - 1022}, {Top, 0x3FFF - 1074}, {Top, 0x3FFF - 1075}, {0xFFFFFFFFFFFFF800, 0x3FFF + 1023}, {0xFFFFFFFFFFFFFC00, 0x3FFF + 1023}};
F80 special(Rng& g) {
    F80 x = Special[g.below(std::size(Special))];
    x.se |= static_cast<u16>(g.next() >> 63 << 15);
    return x;
}
F80 odd(Rng& g) {   // the encodings no x87 operation produces: pseudo-denormals, and the unsupported ones
    const unsigned sign = static_cast<unsigned>(g.next() >> 63) << 15;
    const u64 v = g.below(4) == 0 ? 0 : g.next() >> (1 + g.below(2) * g.below(63));
    if (g.below(2) == 0) return make(sign, v | Top);
    return make(sign | (g.below(3) == 0 ? 0x7FFFu : 1 + g.below(0x7FFE)), v & ~Top);
}
F80 any(Rng& g) {
    switch (g.below(16)) {
        case 0: return special(g);
        case 1: return g.below(4) == 0 ? odd(g) : at(g, g.range(-0x3FFF - 64, 0x3FFF));
        case 2: case 3: return at(g, g.range(-0x3FFF, 0x3FFF));
        case 4: return x87_from_f32(std::bit_cast<float>(static_cast<u32>(g.next())));
        case 5: return x87_from_f64(std::bit_cast<double>(g.next()));
        case 6: return x87_from_i64(static_cast<std::int64_t>(g.next()) >> g.below(64));
        default: return at(g, g.range(-70, 70));
    }
}
int exponent(F80 x) { return (x.se & 0x7FFF) - 0x3FFF; }
void put(Cell& c, F80 a, F80 b) { c.a = a.sig, c.ase = a.se, c.b = b.sig, c.bse = b.se; }

void pair(Rng& g, Cell& c) {
    F80 a = any(g), b = any(g);
    switch (g.below(10)) {
        case 0: case 1: a = at(g, g.range(-40, 40)), b = at(g, exponent(a) + g.range(-3, 3)); break;
        case 2:   // cancellation
            a = at(g, g.range(-0x3FFF, 0x3FFE));
            b = make((a.se ^ (g.next() & 0x8000)) & 0xFFFF, a.sig + (g.next() >> g.range(20, 63)));
            if ((a.se & 0x7FFF) != 0) b.sig |= Top; else b.sig &= ~Top;
            break;
        case 3: a = at(g, g.range(-40, 40)), b = at(g, exponent(a) - g.range(20, 130)); if (g.below(2)) std::swap(a, b); break;
        case 4: {   // products and quotients at both ends of the range
            a = at(g, g.range(-0x3FFF, 0x3FFF));
            const int end = g.below(2) ? 0x3FFF : -0x3FFF;
            b = at(g, (g.below(2) ? end - exponent(a) : exponent(a) - end) + g.range(-70, 3));
            break;
        }
        case 5: case 6: {   // products of exactly one bit more than a precision; the quotient back
            static constexpr int P[] = {24, 53, 64};
            const int p = P[g.below(3)] + g.range(0, 1), k = g.range(1, p - 1);
            a = make(at(g, g.range(-60, 60)).se, topbits(g.next() | Top, k > 63 ? 63 : k) | Top >> ((k > 63 ? 63 : k) - 1));
            b = make(at(g, g.range(-60, 60)).se, topbits(g.next() | Top, p - k > 63 ? 63 : p - k) | Top >> ((p - k > 63 ? 63 : p - k) - 1));
            if (g.below(2)) a = x87_mul(x87_ctx_default(), a, b);
            break;
        }
        case 7: if (g.below(4) == 0) b = a; break;   // x * x, x + x, x - x
        default: break;
    }
    put(c, a, b);
}
template <Mem M> void with_memory(Rng& g, Cell& c) {
    pair(g, c);
    const F80 b = make(c.bse, c.b);
    if (M == M32) c.m = g.below(4) == 0 ? g.next() & 0xFFFFFFFF : std::bit_cast<u32>(x87_to_f32(x87_ctx_default(), b));
    else if (M == M64) c.m = g.below(4) == 0 ? g.next() : std::bit_cast<u64>(x87_to_f64(x87_ctx_default(), b));
    else c.m = g.below(8) == 0 ? (g.next() & 1 ? Top >> (M == I16 ? 48 : M == I32 ? 32 : 0) : 0) - (g.next() & 1)
                               : static_cast<u64>(static_cast<std::int64_t>(g.next()) >> g.below(64));
    if ((M == M32 || M == M64) && g.below(32) == 0) {   // NaNs, denormals and the ends of the format
        const u64 v = g.next() >> g.below(60), sign = g.next() & 1, e = g.below(2) ? 0 : ~0ull;
        c.m = M == M32 ? (sign << 31 | (e & 0xFF) << 23 | (v & 0x7FFFFF)) : (sign << 63 | (e & 0x7FF) << 52 | (v & 0xFFFFFFFFFFFFF));
    }
}
void one(Rng& g, Cell& c) { put(c, any(g), any(g)); }
void square(Rng& g, Cell& c) {
    F80 a = any(g);
    if (g.below(4) == 0) a.sig = topbits(a.sig, g.range(1, 32)), a = x87_mul(x87_ctx_default(), a, a);
    if (g.below(8) != 0) a.se &= 0x7FFF;
    put(c, a, F80{});
}
// Values at a store: near the format's range, its ends and halves.
template <Mem M> void stored(Rng& g, Cell& c) {
    F80 a = any(g);
    const unsigned how = g.below(4);
    if (M == M32 && how == 0) a = at(g, g.range(-152, -120));
    if (M == M32 && how == 1) a = at(g, g.range(-126, 128));
    if (M == M64 && how == 0) a = at(g, g.range(-1077, -1010));
    if (M == M64 && how == 1) a = at(g, g.range(-1022, 1024));
    if (M >= I16) {
        const int bits = M == I16 ? 16 : M == I32 ? 32 : 64;
        if (how <= 1) a = at(g, g.range(-3, bits + 1));
        if (how == 2) {   // n, n + 1/2 and their neighbours, n near a limit now and then
            const int e = g.below(3) == 0 ? bits - 1 - static_cast<int>(g.below(2)) : g.range(0, bits - 1);
            u64 s = topbits(g.next() | Top | (g.below(3) == 0 ? ~0ull : 0), e + 1);
            if (e < 63 && g.below(2)) s |= Top >> (e + 1);
            a = make((g.next() & 0x8000) | static_cast<unsigned>(e + 0x3FFF), (s + g.below(3) - 1) | Top);
        }
    }
    put(c, a, F80{});
}
void scaled(Rng& g, Cell& c) {
    F80 a = any(g), b = any(g);
    const unsigned how = g.below(4);
    if (how != 0) b = at(g, g.range(-3, 15));
    if (how == 1) {   // to the ends of the range
        const int by = (g.below(2) ? 0x3FFF : -0x3FFF) - exponent(a) + g.range(-68, 4);
        b = x87_from_i32(by);
    }
    put(c, a, b);
}
void divided(Rng& g, Cell& c) {
    F80 a = any(g), b = any(g);
    if (g.below(4) != 0) {
        b = at(g, g.range(-0x3FFF - 30, 0x3FFF - 80));
        a = at(g, exponent(b) + g.range(-3, 70));
        if (g.below(4) == 0) a = x87_mul(x87_ctx_default(), b, x87_from_i32(g.range(1, 40))), a.sig ^= g.below(3);
        if ((a.se & 0x7FFF) != 0) a.sig |= Top;
    }
    put(c, a, b);
}
F80 full(Rng& g, int lo, int hi) { F80 x = at(g, g.range(lo, hi)); if (g.below(2)) x.sig = g.next() | Top; return x; }
F80 single(F80 x) { return x87_round_f32(x87_ctx_default(), x); }
void angle(Rng& g, Cell& c) {
    F80 a = any(g);
    switch (g.below(8)) {
        case 0: case 1: a = full(g, -10, 6); break;
        case 2: a = full(g, -70, 62); break;
        case 3: a = single(full(g, -10, 10)); break;
        case 4: a = x87_round_f64(x87_ctx_default(), full(g, -10, 10)); break;
        case 5: {   // next to a multiple of pi / 2
            const x87_ctx_t n = x87_ctx_default();
            a = x87_mul(n, make(0x3FFF, 0xC90FDAA22168C235), x87_from_i64(g.range(1, 1 << g.range(1, 30))));
            a.sig += g.below(9) - 4, a.sig |= Top, a.se |= static_cast<u16>(g.next() & 0x8000);
            break;
        }
        case 6: a = full(g, 55, 66); break;
        default: break;
    }
    put(c, a, F80{});
}
void ratio(Rng& g, Cell& c) {   // fpatan
    F80 a = any(g), b = any(g);
    const unsigned how = g.below(8);
    if (how < 4) a = full(g, -20, 20), b = full(g, exponent(a) - 4, exponent(a) + 4);
    else if (how == 4) a = full(g, -40, 40), b = full(g, exponent(a) - 70, exponent(a) + 70);
    else if (how == 5) a = single(full(g, -10, 10)), b = single(full(g, -10, 10));
    else if (how == 6) a = full(g, -40, 40), b = make(a.se ^ (g.next() & 0x8000), (a.sig + g.below(65) - 32) | Top);
    put(c, a, b);
}
template <bool PlusOne> void logarithm(Rng& g, Cell& c) {
    F80 a = any(g), b = any(g);
    const unsigned how = g.below(8);
    if (!PlusOne) {
        if (how < 3) a = full(g, -20, 20);
        if (how == 3) a = full(g, -0x3FFE, 0x3FFE);
        if (how == 4) { a = make(0x3FFF, Top + (g.next() >> g.range(1, 63))); if (g.below(2)) a = make(0x3FFE, ~a.sig | Top); }
        if (how == 5) a = single(full(g, -10, 10));
        if (how < 6 || g.below(4) != 0) a.se &= 0x7FFF;
    } else {
        if (how < 6) a = full(g, -70, -2);
        if (how < 3) a = full(g, -8, -2);
    }
    if (how < 6) b = g.below(2) ? make(0x3FFF, Top) : g.below(4) ? full(g, -20, 20) : make(0x3FFE, 0xB17217F7D1CF79AC);
    put(c, a, b);
}
void power(Rng& g, Cell& c) {
    F80 a = any(g);
    const unsigned how = g.below(8);
    if (how < 4) a = full(g, -8, -1);
    if (how == 4) a = full(g, -75, -1);
    if (how == 5) a = single(full(g, -10, -1));
    put(c, a, F80{});
}

// ---- the table ----------------------------------------------------------------------------------------------------

enum Result { Stack, Float, Double, Int16, Int32, Int64, Codes };
struct Op {
    const char* name;
    void (*hardware)(Cell*);
    Want (*model)(const Mode&, const Cell&);
    void (*input)(Rng&, Cell&);
    Result result;
    unsigned defined;      // the condition codes the instruction defines
    bool derive_c1;        // C1 = rounded up: away from the result of rounding toward zero
};
enum Class { Main, PseudoDenormal, Unsupported, Outside, Classes };
constexpr const char* ClassName[] = {"main", "pseudo-denormal", "unsupported", "outside"};

#define ARITH(K, operation, st0, sti, pop, m32, m64, i16, i32) \
    {"f" operation " st,st(1)", HW(TWO, st0, KEEP2), arith<K, None, 0>, pair, Stack, C1, true}, \
    {"f" operation " st(1),st", HW(TWO, sti, KEEP2), arith<K, None, 1>, pair, Stack, C1, true}, \
    {"f" operation "p st(1),st", HW(TWO, pop, KEEP), arith<K, None, 2>, pair, Stack, C1, true}, \
    {"f" operation " m32", HW(TWO, m32 " 32(%0)", KEEP2), arith<K, M32, 0>, with_memory<M32>, Stack, C1, true}, \
    {"f" operation " m64", HW(TWO, m64 " 32(%0)", KEEP2), arith<K, M64, 0>, with_memory<M64>, Stack, C1, true}, \
    {"fi" operation " m16", HW(TWO, i16 " 32(%0)", KEEP2), arith<K, I16, 0>, with_memory<I16>, Stack, C1, true}, \
    {"fi" operation " m32", HW(TWO, i32 " 32(%0)", KEEP2), arith<K, I32, 0>, with_memory<I32>, Stack, C1, true}
#define BYTES(a, b) ".byte 0x" #a ",0x" #b   // assemblers disagree on the names of these
// The register forms other than st(1); R is the model's K where st(3) is the destination (see below).
#define REGISTERS(K, R, operation, st0, st3, sti) \
    {"f" operation " st,st(0)", HW(TWO, BYTES(d8, st0), KEEP2), itself<K>, pair, Stack, C1, true}, \
    {"f" operation " st,st(3)", HW(DEEP, BYTES(d8, st3), KEEP DROP "fstpt 56(%0)\n\t"), arith<K, None, 0>, pair, Stack, C1, true}, \
    {"f" operation " st(3),st", HW(DEEP, BYTES(dc, sti), KEEP DROP "fstpt 56(%0)\n\t"), arith<R, None, 1>, pair, Stack, C1, true}, \
    {"f" operation "p st(3),st", HW(DEEP, BYTES(de, sti), DROP KEEP), arith<R, None, 2>, pair, Stack, C1, true}
#define CODES(name, hw, model, input) {name, hw, model, input, Codes, CC, false}
#define EFLAGS "setb 92(%0)\n\tsete 93(%0)\n\tsetp 94(%0)"
#define TRANSCENDENTAL(name, K, load, keep, input, codes) {name, HW(load, name, keep), trans<K>, input, Stack, codes, false}

// In "fsub st(1),st" the first operand is the destination: st(1) = st(1) - st; "fsubr" subtracts the other way.
// The model's K is ST0 op y, so those forms take the opposite K.
const Op Ops[] = {
    {"fld m80", HW("", "fldt (%0)", KEEP), load80, one, Stack, C1, false},
    {"fld m32", HW("", "flds 32(%0)", KEEP), load<M32>, with_memory<M32>, Stack, C1, false},
    {"fld m64", HW("", "fldl 32(%0)", KEEP), load<M64>, with_memory<M64>, Stack, C1, false},
    {"fld st(1)", HW(TWO, "fld %%st(1)", KEEP2), duplicate, one, Stack, C1, false},
    {"fxch", HW(TWO, "fxch", KEEP2), exchange, one, Stack, C1, false},
    {"fst st(1)", HW(TWO, "fst %%st(1)", KEEP2), copy<false>, one, Stack, C1, false},
    {"fstp st(1)", HW(TWO, "fstp %%st(1)", KEEP), copy<true>, one, Stack, C1, false},
    {"fild m16", HW("", "filds 32(%0)", KEEP), load<I16>, with_memory<I16>, Stack, C1, false},
    {"fild m32", HW("", "fildl 32(%0)", KEEP), load<I32>, with_memory<I32>, Stack, C1, false},
    {"fild m64", HW("", "fildll 32(%0)", KEEP), load<I64>, with_memory<I64>, Stack, C1, false},
    {"fstp m80", HW(ONE, "fstpt 40(%0)", ""), load80, one, Stack, C1, false},
    {"fst m32", HW(ONE, "fsts 72(%0)", ""), store<M32>, stored<M32>, Float, C1, true},
    {"fstp m32", HW(ONE, "fstps 72(%0)", ""), store<M32>, stored<M32>, Float, C1, true},
    {"fst m64", HW(ONE, "fstl 72(%0)", ""), store<M64>, stored<M64>, Double, C1, true},
    {"fstp m64", HW(ONE, "fstpl 72(%0)", ""), store<M64>, stored<M64>, Double, C1, true},
    {"fist m16", HW(ONE, "fists 72(%0)", ""), store<I16>, stored<I16>, Int16, C1, true},
    {"fistp m16", HW(ONE, "fistps 72(%0)", ""), store<I16>, stored<I16>, Int16, C1, true},
    {"fist m32", HW(ONE, "fistl 72(%0)", ""), store<I32>, stored<I32>, Int32, C1, true},
    {"fistp m32", HW(ONE, "fistpl 72(%0)", ""), store<I32>, stored<I32>, Int32, C1, true},
    {"fistp m64", HW(ONE, "fistpll 72(%0)", ""), store<I64>, stored<I64>, Int64, C1, true},
    {"fld1", HW("", "fld1", KEEP), constant<One>, one, Stack, C1, false},
    {"fldz", HW("", "fldz", KEEP), constant<Zero>, one, Stack, C1, false},
    {"fldpi", HW("", "fldpi", KEEP), constant<Pi>, one, Stack, C1, false},
    {"fldl2e", HW("", "fldl2e", KEEP), constant<L2e>, one, Stack, C1, false},
    {"fldl2t", HW("", "fldl2t", KEEP), constant<L2t>, one, Stack, C1, false},
    {"fldlg2", HW("", "fldlg2", KEEP), constant<Lg2>, one, Stack, C1, false},
    {"fldln2", HW("", "fldln2", KEEP), constant<Ln2>, one, Stack, C1, false},
    ARITH(Add, "add", BYTES(d8, c1), BYTES(dc, c1), BYTES(de, c1), "fadds", "faddl", "fiadds", "fiaddl"),
    ARITH(Mul, "mul", BYTES(d8, c9), BYTES(dc, c9), BYTES(de, c9), "fmuls", "fmull", "fimuls", "fimull"),
    {"fsub st,st(1)", HW(TWO, BYTES(d8, e1), KEEP2), arith<Sub, None, 0>, pair, Stack, C1, true},
    {"fsubr st,st(1)", HW(TWO, BYTES(d8, e9), KEEP2), arith<SubR, None, 0>, pair, Stack, C1, true},
    {"fsub st(1),st", HW(TWO, BYTES(dc, e9), KEEP2), arith<SubR, None, 1>, pair, Stack, C1, true},
    {"fsubr st(1),st", HW(TWO, BYTES(dc, e1), KEEP2), arith<Sub, None, 1>, pair, Stack, C1, true},
    {"fsubp st(1),st", HW(TWO, BYTES(de, e9), KEEP), arith<SubR, None, 2>, pair, Stack, C1, true},
    {"fsubrp st(1),st", HW(TWO, BYTES(de, e1), KEEP), arith<Sub, None, 2>, pair, Stack, C1, true},
    {"fsub m32", HW(TWO, "fsubs 32(%0)", KEEP2), arith<Sub, M32, 0>, with_memory<M32>, Stack, C1, true},
    {"fsub m64", HW(TWO, "fsubl 32(%0)", KEEP2), arith<Sub, M64, 0>, with_memory<M64>, Stack, C1, true},
    {"fsubr m32", HW(TWO, "fsubrs 32(%0)", KEEP2), arith<SubR, M32, 0>, with_memory<M32>, Stack, C1, true},
    {"fsubr m64", HW(TWO, "fsubrl 32(%0)", KEEP2), arith<SubR, M64, 0>, with_memory<M64>, Stack, C1, true},
    {"fisub m16", HW(TWO, "fisubs 32(%0)", KEEP2), arith<Sub, I16, 0>, with_memory<I16>, Stack, C1, true},
    {"fisub m32", HW(TWO, "fisubl 32(%0)", KEEP2), arith<Sub, I32, 0>, with_memory<I32>, Stack, C1, true},
    {"fisubr m16", HW(TWO, "fisubrs 32(%0)", KEEP2), arith<SubR, I16, 0>, with_memory<I16>, Stack, C1, true},
    {"fisubr m32", HW(TWO, "fisubrl 32(%0)", KEEP2), arith<SubR, I32, 0>, with_memory<I32>, Stack, C1, true},
    {"fdiv st,st(1)", HW(TWO, BYTES(d8, f1), KEEP2), arith<Div, None, 0>, pair, Stack, C1, true},
    {"fdivr st,st(1)", HW(TWO, BYTES(d8, f9), KEEP2), arith<DivR, None, 0>, pair, Stack, C1, true},
    {"fdiv st(1),st", HW(TWO, BYTES(dc, f9), KEEP2), arith<DivR, None, 1>, pair, Stack, C1, true},
    {"fdivr st(1),st", HW(TWO, BYTES(dc, f1), KEEP2), arith<Div, None, 1>, pair, Stack, C1, true},
    {"fdivp st(1),st", HW(TWO, BYTES(de, f9), KEEP), arith<DivR, None, 2>, pair, Stack, C1, true},
    {"fdivrp st(1),st", HW(TWO, BYTES(de, f1), KEEP), arith<Div, None, 2>, pair, Stack, C1, true},
    {"fdiv m32", HW(TWO, "fdivs 32(%0)", KEEP2), arith<Div, M32, 0>, with_memory<M32>, Stack, C1, true},
    {"fdiv m64", HW(TWO, "fdivl 32(%0)", KEEP2), arith<Div, M64, 0>, with_memory<M64>, Stack, C1, true},
    {"fdivr m32", HW(TWO, "fdivrs 32(%0)", KEEP2), arith<DivR, M32, 0>, with_memory<M32>, Stack, C1, true},
    {"fdivr m64", HW(TWO, "fdivrl 32(%0)", KEEP2), arith<DivR, M64, 0>, with_memory<M64>, Stack, C1, true},
    {"fidiv m16", HW(TWO, "fidivs 32(%0)", KEEP2), arith<Div, I16, 0>, with_memory<I16>, Stack, C1, true},
    {"fidiv m32", HW(TWO, "fidivl 32(%0)", KEEP2), arith<Div, I32, 0>, with_memory<I32>, Stack, C1, true},
    {"fidivr m16", HW(TWO, "fidivrs 32(%0)", KEEP2), arith<DivR, I16, 0>, with_memory<I16>, Stack, C1, true},
    {"fidivr m32", HW(TWO, "fidivrl 32(%0)", KEEP2), arith<DivR, I32, 0>, with_memory<I32>, Stack, C1, true},
    {"fsqrt", HW(ONE, "fsqrt", KEEP), unary<Sqrt>, square, Stack, C1, true},
    {"fabs", HW(ONE, "fabs", KEEP), unary<Abs>, one, Stack, C1, false},
    {"fchs", HW(ONE, "fchs", KEEP), unary<Chs>, one, Stack, C1, false},
    {"frndint", HW(ONE, "frndint", KEEP), unary<Rndint>, stored<I64>, Stack, C1, true},
    {"fscale", HW(TWO, "fscale", KEEP2), scale, scaled, Stack, C1, true},
    {"fxtract", HW(ONE, "fxtract", KEEP2), unary<Extract>, one, Stack, C1, false},
    CODES("fcom st(1)", HW(TWO, "fcom %%st(1)", ""), (compare<false, None, false>), pair),
    CODES("fcomp st(1)", HW(TWO, "fcomp %%st(1)", ""), (compare<false, None, false>), pair),
    CODES("fcompp", HW(TWO, "fcompp", ""), (compare<false, None, false>), pair),
    CODES("fcom m32", HW(TWO, "fcoms 32(%0)", ""), (compare<false, M32, false>), with_memory<M32>),
    CODES("fcomp m32", HW(TWO, "fcomps 32(%0)", ""), (compare<false, M32, false>), with_memory<M32>),
    CODES("fcom m64", HW(TWO, "fcoml 32(%0)", ""), (compare<false, M64, false>), with_memory<M64>),
    CODES("fcomp m64", HW(TWO, "fcompl 32(%0)", ""), (compare<false, M64, false>), with_memory<M64>),
    CODES("ficom m16", HW(TWO, "ficoms 32(%0)", ""), (compare<false, I16, false>), with_memory<I16>),
    CODES("ficom m32", HW(TWO, "ficoml 32(%0)", ""), (compare<false, I32, false>), with_memory<I32>),
    CODES("fucom st(1)", HW(TWO, "fucom %%st(1)", ""), (compare<true, None, false>), pair),
    CODES("fucomp st(1)", HW(TWO, "fucomp %%st(1)", ""), (compare<true, None, false>), pair),
    CODES("fucompp", HW(TWO, "fucompp", ""), (compare<true, None, false>), pair),
    CODES("ftst", HW(ONE, "ftst", ""), test_zero, one),
    CODES("fxam", HW(ONE, "fxam", ""), examine, one),
    {"fcomi", HW(TWO, "fcomi %%st(1),%%st\n\t" EFLAGS, ""), compare<false, None, true>, pair, Codes, C1, false},
    {"fcomip", HW(TWO, "fcomip %%st(1),%%st\n\t" EFLAGS, ""), compare<false, None, true>, pair, Codes, C1, false},
    {"fucomi", HW(TWO, "fucomi %%st(1),%%st\n\t" EFLAGS, ""), compare<true, None, true>, pair, Codes, C1, false},
    {"fucomip", HW(TWO, "fucomip %%st(1),%%st\n\t" EFLAGS, ""), compare<true, None, true>, pair, Codes, C1, false},
    TRANSCENDENTAL("fprem", Prem, TWO, KEEP2, divided, CC),
    TRANSCENDENTAL("fprem1", Prem1, TWO, KEEP2, divided, CC),
    TRANSCENDENTAL("fsin", Sin, ONE, KEEP, angle, C1 | C2),
    TRANSCENDENTAL("fcos", Cos, ONE, KEEP, angle, C1 | C2),
    TRANSCENDENTAL("fsincos", SinCos, ONE, KEEP2, angle, C1 | C2),
    TRANSCENDENTAL("fptan", Tan, ONE, KEEP2, angle, C1 | C2),
    TRANSCENDENTAL("fpatan", Atan, TWO, KEEP, ratio, C1),
    TRANSCENDENTAL("fyl2x", Yl2x, TWO, KEEP, logarithm<false>, C1),
    TRANSCENDENTAL("fyl2xp1", Yl2xp1, TWO, KEEP, logarithm<true>, C1),
    TRANSCENDENTAL("f2xm1", F2xm1, ONE, KEEP, power, C1),
    // An instruction's place in the table is part of its inputs: new ones go to the end.
    REGISTERS(Add, Add, "add", c0, c3, c3),
    REGISTERS(Mul, Mul, "mul", c8, cb, cb),
    REGISTERS(Sub, SubR, "sub", e0, e3, eb),
    REGISTERS(SubR, Sub, "subr", e8, eb, e3),
    REGISTERS(Div, DivR, "div", f0, f3, fb),
    REGISTERS(DivR, Div, "divr", f8, fb, f3),
    {"fld st(0)", HW(ONE, "fld %%st(0)", KEEP2), copy<false>, one, Stack, C1, false},
    {"fld st(3)", HW(DEEP, "fld %%st(3)", KEEP2), duplicate, one, Stack, C1, false},
    {"fxch st(3)", HW(DEEP, "fxch %%st(3)", KEEP DROP "fstpt 56(%0)\n\t"), exchange, one, Stack, C1, false},
    {"fstp st(0)", HW(TWO, "fstp %%st(0)", KEEP), drop, one, Stack, C1, false},
    {"fstp st(3)", HW(DEEP, "fstp %%st(3)", DROP KEEP), copy<true>, one, Stack, C1, false},
};

Class classify(const Op& op, const Cell& c) {
    const bool binary = op.input != one && op.input != angle && op.input != power && op.input != square;
    Class k = Main;
    for (int i = 0; i < (binary ? 2 : 1); ++i) {
        const F80 x = arg(c, i);
        if ((x.se & 0x7FFF) != 0 && x.sig < Top) return Unsupported;
        if ((x.se & 0x7FFF) == 0 && x.sig >= Top) k = PseudoDenormal;
    }
    if (k != Main) return k;
    const int e = exponent(arg(c, 0));
    if (op.input == power && e >= 0 && arg(c, 0).sig != Top && e < 0x4000) return Outside;            // f2xm1: |x| > 1
    if (op.input == angle && e >= 63 && e < 0x4000) return Outside;                                    // the instruction refuses (C2)
    if (op.input == logarithm<true> && e < 0x4000 && (e >= -1 || (e == -2 && arg(c, 0).sig > 0x95F619980C4336F7))) return Outside;
    if (op.input == divided && e < 0x4000 && e - exponent(arg(c, 1)) >= 64) return Outside;           // reduced in part (C2)
    return Main;
}

__extension__ using Wide = __int128;
struct Tally {
    u64 n = 0, value = 0, value64 = 0, value32 = 0, nans = 0, flag[6] = {}, codes = 0;
    u64 beyond = 0;                // results more than one unit away
    Wide ulp = 0;                  // the largest distance
    u64 digest = 0, state = 0;     // the hardware's results; its flags and defined codes
    void add(const Tally& t) {
        n += t.n, value += t.value, value64 += t.value64, value32 += t.value32, nans += t.nans, codes += t.codes, beyond += t.beyond;
        for (int i = 0; i < 6; ++i) flag[i] += t.flag[i];
        if (t.ulp > ulp) ulp = t.ulp;
        digest += t.digest, state += t.state;
    }
};
Wide distance(F80 a, F80 b) {   // units of the last place of the result's format
    const auto line = [](F80 x) {
        const Wide v = (static_cast<Wide>(x.se & 0x7FFF) << 63) + static_cast<Wide>(x.sig & ~Top);
        return x.se & 0x8000 ? -v : v;
    };
    const Wide d = line(a) - line(b);
    return d < 0 ? -d : d;
}
void mix(u64& h, u64 v) { h = (h ^ v) * 0x9FB21C651E98DF25; h ^= h >> 32; }

std::mutex print;
void show(const Op& op, const Cell& c, Class k, const char* what, F80 r, F80 s, const Want& w) {
    const std::lock_guard lock(print);
    fprintf(stderr, "%s cw %04x %s, %s: st0 %04x:%016" PRIx64 " st1 %04x:%016" PRIx64 " m %016" PRIx64
            "\n   hardware %04x:%016" PRIx64 " %04x:%016" PRIx64 " sw %04x ef %d%d%d\n   model    %04x:%016" PRIx64 " %04x:%016" PRIx64 " flags %02x cc %04x ef %x\n",
            op.name, c.cw, ClassName[k], what, c.ase, c.a, c.bse, c.b, c.m, r.se, r.sig, s.se, s.sig, c.sw, c.eflags[0], c.eflags[1], c.eflags[2],
            w.r.se, w.r.sig, w.s.se, w.s.sig, w.flags, w.cc, w.eflags);
}

void run(const Op& op, const Mode& mode, u16 cw, u64 seed, u64 n, Tally* out) {
    Rng g{seed};
    const Mode chop{x87_ctx_make(static_cast<x87_prec_t>(mode.ctx.prec), X87_ROUND_TO_ZERO)};
    for (u64 i = 0; i < n; ++i) {
        Cell c{};
        op.input(g, c);
        c.cw = cw;
        const Class k = classify(op, c);
        op.hardware(&c);
        F80 r = make(c.rse, c.r), s = make(c.sse, c.s);
        switch (op.result) {
            case Float: r = parts(c.m32, 32); break;
            case Double: r = parts(c.m32, 64); break;
            case Int16: r = integer(static_cast<std::int16_t>(c.m32)); break;
            case Int32: r = integer(static_cast<std::int32_t>(c.m32)); break;
            case Int64: r = integer(static_cast<std::int64_t>(c.m32)); break;
            default: break;
        }
        const unsigned eflags = c.eflags[0] | c.eflags[1] << 1 | c.eflags[2] << 2;
        Want w = op.model(mode, c);
        if (op.derive_c1 && (w.flags & X87_EXC_INEXACT) != 0) {
            const Want z = op.model(chop, c);
            const auto larger = [](F80 a, F80 b) { return (a.se & 0x7FFF) != (b.se & 0x7FFF) ? (a.se & 0x7FFF) > (b.se & 0x7FFF) : a.sig > b.sig; };
            if (larger(w.r, z.r) || larger(w.s, z.s)) w.cc |= C1;
        }
        Tally& t = out[k];
        ++t.n;
        const bool wrong = !same(r, w.r) || !same(s, w.s);
        const auto nan_only = [](F80 a, F80 b) { return same(a, b) || (nan(a) && nan(b)); };
        if (wrong && op.result != Codes && nan_only(r, w.r) && nan_only(s, w.s)) {
            if (t.nans++ == 0) show(op, c, k, "NaN bits", r, s, w);
        } else if (wrong) {
            if (t.value++ == 0) show(op, c, k, "result", r, s, w);
            const Wide d = std::max(distance(r, w.r), distance(s, w.s));
            t.beyond += d > 1;
            if (d > t.ulp) t.ulp = d;
        }
        if (op.result == Stack) {
            const auto f32 = [&](F80 x) { return std::bit_cast<u32>(x87_to_f32(mode.ctx, x)); };
            const auto f64 = [&](F80 x) { return std::bit_cast<u64>(x87_to_f64(mode.ctx, x)); };
            if (std::strcmp(op.name, "fstp m80") != 0 && k != Unsupported) {   // ST0 was stored by the hardware too
                t.value32 += c.m32 != f32(w.r) || (wrong && f32(s) != f32(w.s));
                t.value64 += c.m64 != f64(w.r) || (wrong && f64(s) != f64(w.s));
            }
        }
        const unsigned off = (c.sw ^ w.flags) & 0x3F;
        for (int b = 0; b < 6; ++b) t.flag[b] += off >> b & 1;
        if (off != 0 && t.flag[0] + t.flag[1] + t.flag[2] + t.flag[3] + t.flag[4] + t.flag[5] <= 1) show(op, c, k, "flags", r, s, w);
        if (((c.sw ^ w.cc) & op.defined) != 0 || eflags != w.eflags) {
            if (t.codes++ == 0) show(op, c, k, "condition codes", r, s, w);
        }
        u64 h = i, q = i;
        for (const u64 v : {r.sig, static_cast<u64>(r.se), s.sig, static_cast<u64>(s.se), c.m32, c.m64}) mix(h, v);
        mix(q, (c.sw & (0x3Fu | op.defined)) | static_cast<u64>(eflags) << 16);
        t.digest += h, t.state += q;
    }
}

}  // namespace

int main(int argc, char** argv) {
    const u64 inputs = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 1000000;
    const unsigned threads = argc > 2 ? static_cast<unsigned>(std::atoi(argv[2])) : 4;
    const std::string only = argc > 3 ? argv[3] : "*";
    constexpr u64 Chunk = 250000;
    constexpr int Controls = 12;
    static constexpr x87_prec_t Precision[] = {X87_PREC_24, X87_PREC_53, X87_PREC_64};
    static constexpr unsigned Field[] = {0, 2, 3};
    constexpr size_t Count = std::size(Ops);
    const u64 chunks = (inputs + Chunk - 1) / Chunk;
    std::vector<Tally> all(Count * Controls * Classes);
    std::mutex merge;
    std::atomic<u64> next{0};
    const auto wanted = [&](const char* name) {
        return only.back() == '*' ? std::strncmp(name, only.c_str(), only.size() - 1) == 0 : only == name;
    };
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < threads; ++t)
        pool.emplace_back([&] {
            for (u64 job; (job = next++) < Count * Controls * chunks;) {
                const size_t o = job / (Controls * chunks), w = job / chunks % Controls;
                if (!wanted(Ops[o].name)) continue;
                const Mode mode{x87_ctx_make(Precision[w / 4], static_cast<x87_round_t>(w % 4))};
                Tally part[Classes];
                run(Ops[o], mode, static_cast<u16>(0x7F | Field[w / 4] << 8 | (w % 4) << 10), 0x5EED0000ull * 1000003 + job % chunks * 7919 + ((o * Controls + w) << 40),
                    std::min(Chunk, inputs - job % chunks * Chunk), part);
                const std::lock_guard lock(merge);
                for (int k = 0; k < Classes; ++k) all[(o * Controls + w) * Classes + static_cast<size_t>(k)].add(part[k]);
            }
        });
    for (std::thread& t : pool) t.join();
    printf("name\tcw\tclass\tinputs\tresult\tbeyond\tulp\tas64\tas32\tnan\tIE\tDE\tZE\tOE\tUE\tPE\tcodes\tdigest\tstate\n");
    for (size_t i = 0; i < all.size(); ++i) {
        const Tally& t = all[i];
        if (t.n == 0) continue;
        const size_t w = i / Classes % Controls;
        printf("%s\t%04x\t%s\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%.0Lf\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64, Ops[i / Classes / Controls].name,
               static_cast<unsigned>(0x7F | Field[w / 4] << 8 | (w % 4) << 10), ClassName[i % Classes], t.n, t.value, t.beyond, static_cast<long double>(t.ulp), t.value64, t.value32, t.nans);
        for (const u64 f : t.flag) printf("\t%" PRIu64, f);
        printf("\t%" PRIu64 "\t%016" PRIx64 "\t%016" PRIx64 "\n", t.codes, t.digest, t.state);
    }
}
