#pragma once

// The text form of lean code (docs/spec/lean-code.md section 9), for reading;
// nothing parses it.

#include <string>

#include "reck2/lean/code.hpp"
#include "reck2/lean/store_host.hpp"
#include "reck2/program/program.hpp"

namespace reck2::lean {

// The records give the behaviours' entry numbers and names.
std::string dump(const program::Module& m, const StoreReading& graph, const Code& code);

}  // namespace reck2::lean
