#pragma once

// The text dump of a program module (docs/spec/graph-bytecode.md section 5):
// one block per entry number in increasing order, then the world objects, the
// script lists and the added classes. It is for reading; nothing parses it.
//
// Entries are listed flat by number, not nested: AddSubBehavior leaves a child
// in its old parent's list, so a behaviour can sit in several lists, even in
// its own, and a nested listing would not end.

#include <string>

#include "reck2/program/program.hpp"

namespace reck2::codec {

std::string dump(const program::Module& m);

}  // namespace reck2::codec
