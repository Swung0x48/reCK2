#pragma once

// The x87 transcendental instructions in F80 form. They come from the shared
// library reck2_bochs_fpu (third_party/bochs-fpu: Bochs files under their own
// licences), which reCK2 calls only through its C header; a target that
// includes this header links reck2_bochs_fpu. The rules and the hardware
// check are in docs/spec/x87-ops.md section 7.

#include "reck2/x87/ops.hpp"
#include "reck2_x87_trans.h"

namespace reck2::x87 {

inline reck2_x87_f80 to_c(F80 x) { return {x.sig, x.se}; }
inline F80 from_c(reck2_x87_f80 x) { return {x.sig, x.se}; }

// fpatan (y is ST1, x is ST0), in the form ci_acos takes it.
inline F80 fpatan(F80 y, F80 x) {
    reck2_x87_f80 r;
    reck2_x87_fpatan(to_c(y), to_c(x), &r);
    return from_c(r);
}

}  // namespace reck2::x87
