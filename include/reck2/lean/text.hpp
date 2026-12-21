#pragma once

// The text form of a lean unit (docs/spec/lean-code.md section 9), for
// reading; nothing parses it. Rows are listed with the entry number and name
// they stand for, then each procedure's code with its labels; branch
// targets are code positions.

#include <string>

#include "reck2/lean/unit.hpp"
#include "reck2/program/program.hpp"

namespace reck2::lean {

std::string dump(const program::Module& m, const Unit& u);

}  // namespace reck2::lean
