// The same two formulas on the x87 class of the game's physics engine, which is what the TAS build of the game runs.
// Built only where its sources are given (IVP_DIR); they are not part of this repository.
#include "model.hpp"
#include <ivu_x87.hxx>

struct Ivp {
    IVP_X87_Arithmetic &x;
    using F = IVP_U_Float80;
    F load(float v) const { return x.load(v); }
    float store(const F &v) const { return x.store_float(v); }
    F add(const F &a, const F &b) const { return x.add(a, b); }
    F sub(const F &a, const F &b) const { return x.subtract(a, b); }
    F mul(const F &a, const F &b) const { return x.multiply(a, b); }
    F div(const F &a, const F &b) const { return x.divide(a, b); }
    F sqrt(const F &a) const { return x.square_root(a); }
    bool equal(const F &a, const F &b) const { return x.compare(a, b) == IVP_X87_Arithmetic::EQUAL; }
};
void ivp_precision(int bits) {
    IVP_X87_Control::set({bits == 64 ? IVP_X87_Arithmetic::PRECISION_64 : IVP_X87_Arithmetic::PRECISION_24, IVP_X87_Arithmetic::ROUND_NEAREST});
}
void ivp_follow(const float *in, float *out) { IVP_X87_Arithmetic x(IVP_X87_Control::current()); follow_model(Ivp{x}, in, out); }
void ivp_orbit(const float *in, float *out) { IVP_X87_Arithmetic x(IVP_X87_Control::current()); orbit_model(Ivp{x}, in, out); }
x87_float80_t ivp_op(bool root, x87_float80_t a) {   // the root, or 1 / a
    IVP_X87_Arithmetic x(IVP_X87_Control::current());
    const IVP_U_Float80 v = IVP_U_Float80::from_bits(a.se, a.sig), r = root ? x.square_root(v) : x.divide(x.load(1.0f), v);
    return x87_from_bits(r.get_sign_exponent(), r.get_significand());
}
