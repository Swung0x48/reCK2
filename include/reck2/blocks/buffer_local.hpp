#pragma once

#include <cstdint>

namespace reck2::blocks {

// A non-owning operand of a compiled site. PrintedScript::moved refreshes the
// address and size together. Both pointer widths use the same stencil.
struct alignas(8) BufferLocal {
    void* data;
    std::int32_t size;
    std::uint32_t owner;
};
static_assert(sizeof(BufferLocal) == 16);

}  // namespace reck2::blocks
