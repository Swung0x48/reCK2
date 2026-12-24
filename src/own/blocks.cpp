#include "reck2/own/blocks.hpp"

#include <cstring>

namespace reck2::own {

void fill_freed(void* memory, std::size_t bytes) {
    std::memset(memory, FreedByte, bytes);
}

Block new_block(std::size_t bytes) {
    const std::size_t words = (bytes + sizeof(std::uint64_t) - 1) / sizeof(std::uint64_t);
    auto* const memory = new std::uint64_t[words]();
    return Block(reinterpret_cast<std::byte*>(memory), [memory, words](std::byte*) {
        fill_freed(memory, words * sizeof(std::uint64_t));
        delete[] memory;
    });
}

}  // namespace reck2::own
