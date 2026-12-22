#pragma once
// Variants 3 and 4: the host's float and double. Each function writes what it has and says whether it is proved to be the
// x87's; if not, the caller runs the model. Needs unfused arithmetic (-ffp-contract=off) and round to nearest.
#include "model.hpp"
#include <libx87/cert.h>
#include <cfloat>
#include <cmath>

// The rotation at 64 bits: every product of two floats is exact in the register, every sum of two floats is rounded to
// 64 bits and then to 24, which is the same as once to 24 (64 >= 2 * 24 + 2). So this is plain float arithmetic, but for
// one thing: where sums overflow to opposite infinities the NaN's sign is the host's. The callers refuse a NaN length.
inline void rotate(const float *in, float *n) {
    for (int c = 0; c < 3; ++c) n[c] = in[0] * in[3 + c] + in[1] * in[7 + c] + in[2] * in[11 + c];
}

// ---- 3a: libx87's double-double with its error bounds, 64 bits ------------------------------------------------------
inline bool follow_cert(const float *in, float *out) {
    const double c = double(in[0]) * Milli;   // 48 bits: exact
    bool ok = true;
    for (int k = 0; k < 3; ++k) {
        float f = 0;
        ok &= x87_cert_dd_to_float(x87_cert_dd_mul_f64(c, in[1 + k]), &f);
        const x87_cert_dd_t e = x87_cert_dd_sub_f64(x87_cert_dd_exact(in[13 + k]), in[7 + k]);
        const x87_cert_dd_t s = x87_cert_dd_add_f64(x87_cert_dd_mul_by_f64(e, f), double(in[16 + k]) * in[4 + k]);
        ok &= x87_cert_dd_to_float(x87_cert_dd_add_f64(s, in[10 + k]), &out[k]);
    }
    return ok;
}
inline bool orbit_cert(const float *in, float *out) {
    float n[3]; rotate(in, n);
    x87_cert_dd_t s, m, r;
    if (!x87_cert_dd_dot3_f32(n[2], n[2], n[1], n[1], n[0], n[0], &s) || !x87_cert_dd_sqrt(s, &m) || !x87_cert_dd_div_scalar_by_dd(1.0, m, &r)) return false;
    bool ok = true;
    for (int k = 0; k < 3; ++k) { ok &= x87_cert_dd_to_float(x87_cert_dd_mul_by_f64(r, n[k]), &out[k]); out[k] += out[k]; }
    return ok;   // the comparison with 2 is not needed, see orbit_interval
}

// ---- 3b: plain double, and an interval that holds the x87's register, 64 bits ---------------------------------------
// Rounding to float is monotone: if both ends of an interval around the register round to one float, the store gives it.
inline bool follow_interval(const float *in, float *out) {
    const double c = double(in[0]) * Milli;
    bool ok = true;
    for (int k = 0; k < 3; ++k) {
        const double w = c * in[1 + k];                                        // off by at most 2^-53 + 2^-64
        const float f = float(w);
        const double t = (double(in[13 + k]) - in[7 + k]) * f, d = double(in[16 + k]) * in[4 + k], p = in[10 + k];
        const double r = t + d + p, b = (std::fabs(t) + std::fabs(d) + std::fabs(p)) * 0x1p-50;   // at most 4.01 * 2^-53 of the sum is needed
        const float lo = float(r - b), hi = float(r + b);
        ok &= (float(w * (1 - 0x1p-51)) == float(w * (1 + 0x1p-51))) & (lo == hi) & ((lo != 0) | (b == 0));   // false for a NaN
        out[k] = float(r);
    }
    return ok;
}
inline bool orbit_interval(const float *in, float *out) {
    float n[3]; rotate(in, n);
    const double x = n[0], y = n[1], z = n[2], r = 1 / std::sqrt(z * z + y * y + x * x);
    // x and y are doubled after the store, z before it. Where the length is exactly 2 the x87 leaves n alone, and so
    // does this: r * n is n / 2, which is a float, or a halfway case, which the interval refuses.
    const double h[3] = {r * x, r * y, r * z * 2};
    bool ok = true;
    for (int k = 0; k < 3; ++k) {
        const float o = float(h[k]);
        ok &= float(h[k] * (1 - 0x1p-50)) == float(h[k] * (1 + 0x1p-50));
        out[k] = k < 2 ? o + o : o;
    }
    return ok;
}

// ---- 4: plain float, 24 bits ----------------------------------------------------------------------------------------
// A product is right if it is a normal float beyond the least one, or exactly zero.
inline bool fine(float p, float a, float b) { return (std::fabs(p) > FLT_MIN) | ((p == 0) & ((a == 0) | (b == 0))); }

inline bool follow_float(const float *in, float *out) {
    const float c = in[0] * Milli;
    bool ok = fine(c, in[0], Milli);
    for (int k = 0; k < 3; ++k) {
        const float f = c * in[1 + k], e = in[13 + k] - in[7 + k], t = e * f, d = in[16 + k] * in[4 + k];
        out[k] = t + d + in[10 + k];
        ok &= fine(f, c, in[1 + k]) & fine(t, e, f) & fine(d, in[16 + k], in[4 + k]) & (std::fabs(out[k]) <= FLT_MAX);
    }
    return ok;
}
inline bool orbit_float(const float *in, float *out) {
    float n[3]; bool ok = true;
    for (int c = 0; c < 3; ++c) {
        const float a = in[0] * in[3 + c], b = in[1] * in[7 + c], d = in[2] * in[11 + c];
        n[c] = a + b + d;
        ok &= fine(a, in[0], in[3 + c]) & fine(b, in[1], in[7 + c]) & fine(d, in[2], in[11 + c]);
    }
    const float x = n[0] * n[0], y = n[1] * n[1], z = n[2] * n[2], s = z + y + x, r = 1 / std::sqrt(s);
    ok &= fine(x, n[0], n[0]) & fine(y, n[1], n[1]) & fine(z, n[2], n[2]) & (s <= FLT_MAX);
    for (int k = 0; k < 3; ++k) { const float h = r * n[k]; ok &= fine(h, r, n[k]); out[k] = h + h; }
    return ok;
}
