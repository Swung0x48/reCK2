#include "reck2/own/blocks.hpp"

#include <cstring>

namespace reck2::own {

void fill_freed(void* memory, std::size_t bytes) {
    std::memset(memory, FreedByte, bytes);
}

namespace {

struct ReleaseBlock {
    std::uint64_t* memory;
    std::size_t bytes;
    void operator()(std::byte*) const {
        fill_freed(memory, bytes);
        delete[] memory;
    }
};

}  // namespace

Block new_block(std::size_t bytes) {
    const std::size_t words = bytes / sizeof(std::uint64_t) + (bytes % sizeof(std::uint64_t) != 0);
    auto* const memory = new std::uint64_t[words]();
    return Block(reinterpret_cast<std::byte*>(memory), ReleaseBlock{memory, words * sizeof(std::uint64_t)});
}

std::size_t block_bytes(const Block& block) {
    return std::get_deleter<ReleaseBlock>(block)->bytes;
}

}  // namespace reck2::own
