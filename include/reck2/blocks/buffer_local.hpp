#pragma once

#include <cstdint>

namespace reck2::blocks {

// The buffer of a compiled site. PrintedScript::moved refreshes the address and size together. Both pointer widths use the
// same stencil.
struct alignas(8) BufferPlace {
    const void* data;
    std::int32_t size;
    std::uint32_t owner;
};
// What the block gets when it asks for it: the address is lent (state/mark.hpp).
struct alignas(8) BufferLocal {
    void* data;
    std::int32_t size;
    std::uint32_t owner;
};
static_assert(sizeof(BufferPlace) == 16 && sizeof(BufferLocal) == sizeof(BufferPlace));

}  // namespace reck2::blocks
