#pragma once

// The address table of one linked block (docs/spec/block-table.md section 3): where the values of its parameters are,
// resolved once from the block as it is wired. It hangs on the block (CKBehavior::link_); the views (view.hpp) read it.
// The block's ports need no table: their words lie in its record, and the block has its address.
//
// A link names memory it does not own. Class Kernels (kernels.hpp) makes it and takes it away before that memory goes
// or the wiring changes; one taken away while its block runs lives on until the call has returned.

#include <cstdint>
#include <memory>
#include <vector>

#include "CKAll.h"

#include "reck2/lean/block_table.hpp"
#include "reck2/program/ids.hpp"

struct CKBlockLink {
    // What CK does after an output is written: the bytes also go here, in CKParameterOut::DataChanged's order, the
    // destinations of destinations included.
    struct Copy {
        void* to = nullptr;
        std::uint32_t bytes = 0;
        bool operator==(const Copy&) const = default;
    };
    // One parameter. data is null when only the class's own functions do it right: no source, a source an operation
    // computes, a value that changes size, a destination whose type has a copy function of its own.
    struct Operand {
        void* data = nullptr;
        std::uint32_t size = 0;
        std::uint32_t first = 0;  // outputs: copies[first, first + count)
        std::uint32_t count = 0;
        bool operator==(const Operand&) const = default;
    };

    std::uint32_t inputs = 0, outputs = 0, locals = 0;
    const Operand* input = nullptr;
    const Operand* output = nullptr;
    const Operand* local = nullptr;
    const Copy* copies = nullptr;
    Operand target;               // the target parameter's value; null as above, or no target parameter
    CK_CLASSID target_class = 0;  // what the object must be (CKBehavior::GetTarget)
    // Set only while its kernel runs (view.hpp, CKBehavior::Run): the outputs the block opens are bits here, output 0
    // the lowest, not in their words.
    std::uint64_t* opened = nullptr;
};

namespace reck2::blocks {

// A link, what it points into, and what it was read from.
struct Link : CKBlockLink {
    std::vector<Operand> operands;
    std::vector<Copy> all_copies;
    // The block, its parameters, and everything on the way to a value (shared inputs, sources, destinations of
    // destinations): the link is as it is because of these, whether it reaches their memory or leaves them to CK.
    std::vector<program::Ref> entries;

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
