#pragma once

// The memory records lie in: that of one loose record, or the block of a whole script. Whatever lies in it holds it, so
// a block goes with the last record that leaves it, by an edit, a new block or its end. Memory that goes is filled with
// a pattern first: an address somebody kept past that does not read as the state it had.

#include <cstddef>
#include <cstdint>
#include <memory>

namespace reck2::own {

inline constexpr std::uint8_t FreedByte = 0xDD;
void fill_freed(void* memory, std::size_t bytes);

using Block = std::shared_ptr<std::byte[]>;
// All zero, aligned for 64-bit words.
Block new_block(std::size_t bytes);
// Its size, in whole 64-bit words.
std::size_t block_bytes(const Block& block);

}  // namespace reck2::own
