#pragma once

// The fixed stencils behind those of the step table, in the order of fixed_stencils().

#include <cstdint>

#include "steps.hpp"

namespace reck2::lean {

enum class Fixed : std::uint32_t { Begin, Next, Waiting, VisitedGraph, VisitedSite, CallGraph, CallKernel, Call, Count };
enum class Large : std::uint32_t { Begin, Next, LoadHalf, StoreHalf };  // of large_stencils(), behind the steps

inline std::uint32_t stencil_of(Step step) { return static_cast<std::uint32_t>(step); }
inline std::uint32_t stencil_of(Fixed one) { return static_cast<std::uint32_t>(step_table().size()) + static_cast<std::uint32_t>(one); }
inline std::uint32_t stencil_of(Large one) { return static_cast<std::uint32_t>(step_table().size()) + static_cast<std::uint32_t>(one); }

}  // namespace reck2::lean
