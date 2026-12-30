#pragma once

// Per-instance state of the indexed stencils. The script's immutable descriptor arrays belong
// to the stitcher. Each invocation shares the printed scheduler's work with the body executor.

#include "reck2/lean/region_steps.hpp"

namespace reck2::lean::native::regions {

struct Run {
    Step step;
    const Child* children;
    const Procedure* procedures;
    std::uint64_t active = 0;
};

}  // namespace reck2::lean::native::regions
