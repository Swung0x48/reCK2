#pragma once
// The two formulas on a software model of the x87, operation for operation. Every kernel here has the same shape:
// 19 floats in, 3 floats out.
//   follow (TT Set Dynamic Position): 0 time, 1 force, 4 damping, 7 offset, 10 target, 13 position, 16 delta (x y z each)
//   orbit  (TT Extra, idle):          0 position, 3 rotation matrix (4 x 4, row by row)
#include <libx87/x87.h>

inline constexpr float Milli = 0.001f;

// A provides F (a register), load, store, add, sub, mul, div, sqrt, equal.
template <class A> void follow_model(A x, const float *in, float *out) {
    const auto c = x.mul(x.load(in[0]), x.load(Milli));   // stays in the register
    for (int k = 0; k < 3; ++k) {
        const float f = x.store(x.mul(c, x.load(in[1 + k])));
        out[k] = x.store(x.add(x.add(x.mul(x.sub(x.load(in[13 + k]), x.load(in[7 + k])), x.load(f)),
                                     x.mul(x.load(in[16 + k]), x.load(in[4 + k]))), x.load(in[10 + k])));
    }
}

template <class A> void orbit_model(A x, const float *in, float *out) {
    auto f = [&](auto v) { return x.load(x.store(v)); };   // stored to a float and loaded again
    float n[3];
    for (int c = 0; c < 3; ++c)
        n[c] = x.store(x.add(f(x.add(f(x.mul(x.load(in[0]), x.load(in[3 + c]))), f(x.mul(x.load(in[1]), x.load(in[7 + c]))))),
                             f(x.mul(x.load(in[2]), x.load(in[11 + c])))));
    const auto nx = x.load(n[0]), ny = x.load(n[1]), nz = x.load(n[2]);
    const auto m = x.sqrt(x.add(x.add(x.mul(nz, nz), x.mul(ny, ny)), x.mul(nx, nx)));
    if (x.equal(m, x.load(2.0f))) { for (int k = 0; k < 3; ++k) out[k] = n[k]; return; }
    const auto r = x.div(x.load(1.0f), m);
    const auto hx = f(x.mul(r, nx)), hy = f(x.mul(ny, r)), hz = x.mul(r, nz);
    out[0] = x.store(x.add(hx, hx)); out[1] = x.store(x.add(hy, hy)); out[2] = x.store(x.add(hz, hz));
}

struct LibX87 {
    x87_ctx_t c;
    explicit LibX87(int precision) : c(x87_ctx_make(precision == 64 ? X87_PREC_64 : X87_PREC_24, X87_ROUND_NEAREST)) {}
    using F = x87_float80_t;
    F load(float v) const { return x87_from_f32(v); }
    float store(F v) const { return x87_to_f32(c, v); }
    F add(F a, F b) const { return x87_add(c, a, b); }
    F sub(F a, F b) const { return x87_sub(c, a, b); }
    F mul(F a, F b) const { return x87_mul(c, a, b); }
    F div(F a, F b) const { return x87_div(c, a, b); }
    F sqrt(F a) const { return x87_sqrt(c, a); }
    bool equal(F a, F b) const { return x87_compare(a, b) == X87_EQUAL; }
};
