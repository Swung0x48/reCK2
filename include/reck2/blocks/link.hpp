#pragma once

// Makes the address table of a block (own/block_link.hpp).

#include <vector>

#include "CKAll.h"

#include "reck2/lean/block_table.hpp"
#include "reck2/own/block_link.hpp"
#include "reck2/program/ids.hpp"

namespace reck2::blocks {

// A link, what it points into, and what it was read from.
struct Link : CKBlockLink {
    std::vector<Operand> operands;
    std::vector<Copy> all_copies;
    // The block, its parameters, and everything on the way to a value (shared inputs, sources, destinations of
    // destinations): the link is as it is because of these, whether it reaches their memory or leaves them to CK.
    std::vector<program::Ref> entries;
    // Of them the parameters whose bytes it can name. Where the others keep theirs is nothing to it, and strings move
    // all the time.
    std::vector<program::Ref> values;

    // Whether both say the same, wherever their tables lie.
    bool same(const Link& o) const;
};

// The parameter's bytes stay where they are while their size does, and writing is copying them. Pointers are among them,
// which own::fixed_size, the arena's question, leaves out.
bool fixed_size(CKParameter* p);

// Whether a block of this kind may run as something else than CK's own: one whose row says NeedsSources only when every
// input has a source.
bool has_its_sources(const lean::BlockRow& row, CKBehavior* block);

// Reads the block's wiring into `link`. The block itself is left alone.
void link_block(CKBehavior* block, Link& link);

}  // namespace reck2::blocks
