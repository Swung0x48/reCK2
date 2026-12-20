#pragma once

// RealBlocks (docs/impl/n1-handles.md, the rules of the round): the building
// blocks whose unchanged source is compiled into this build. A row names the
// source file, its declaration function and the block's own rule; the GUID,
// version and everything else come from the declaration itself.

#include <memory>
#include <optional>
#include <span>

#include "CKAll.h"
#include "reck2/program/ids.hpp"
#include "reck2/vm/vm.hpp"

namespace reck2::ck {

struct RealBlock {
    const char* source;              // path under the BuildingBlocks checkout
    CKObjectDeclaration* (*fill)();  // the source's FillBehavior...Decl
    // What the block's code takes for granted beyond what a caller checks
    // for every block (n1-handles.md H5): a parameter it dereferences without
    // a test, a variable it does not initialise before reading a value into
    // it, the size of the variable a value is copied into. True when the
    // block's state in `vm` gives it all that; nullptr for a block that needs
    // nothing more. Reads the store only (no operation is evaluated).
    bool (*ready)(vm::Vm& vm, program::BehaviorId block);
};

std::span<const RealBlock> real_blocks();

// A block's declaration and the prototype created from it.
struct Declared {
    const RealBlock* block = nullptr;
    std::unique_ptr<CKObjectDeclaration> declaration;
    std::unique_ptr<CKBehaviorPrototype> prototype;
};

// Runs the block's declaration function, then creates its prototype the way CK
// does on first use. std::nullopt if either function fails.
std::optional<Declared> declare(const RealBlock& block);

}  // namespace reck2::ck
