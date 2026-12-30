#pragma once

#include "reck2/lean/print_cpp.hpp"

namespace reck2::lean {

// The compact printer and its revision are independent of the indexed lowering.
// A mixed script uses regions throughout, as the body executor uses wide queues throughout.
bool needs_regions(const Compiled& script);
bool can_print_regions(const Compiled& script);
std::vector<std::uint32_t> library_key(const Compiled& script, const Placement& placement, bool regions);
std::string print_regions(const Compiled& script, const Placement& placement);

}  // namespace reck2::lean
