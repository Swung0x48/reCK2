#pragma once

// RealBlocks (docs/impl/n1-handles.md, the rules of the round): the building
// blocks whose unchanged source is compiled into this build. A row names the
// source file and its declaration function; the GUID, version and everything
// else come from the declaration itself.

#include <memory>
#include <optional>
#include <span>

#include "CKAll.h"

namespace reck2::ck {

struct RealBlock {
    const char* source;              // path under the BuildingBlocks checkout
    CKObjectDeclaration* (*fill)();  // the source's FillBehavior...Decl
};

std::span<const RealBlock> real_blocks();

// A block's declaration and the prototype created from it.
struct Declared {
    std::unique_ptr<CKObjectDeclaration> declaration;
    std::unique_ptr<CKBehaviorPrototype> prototype;
};

// Runs the block's declaration function, then creates its prototype the way CK
// does on first use. std::nullopt if either function fails.
std::optional<Declared> declare(const RealBlock& block);

}  // namespace reck2::ck
