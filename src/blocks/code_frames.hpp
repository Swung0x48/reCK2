#pragma once

// What the system has to know of code that no compiler of the program made (code_memory.hpp), so that an exception or a
// fault below it finds its way to the guard above it, as through compiled code. Two kinds of code are there: stencils and what
// they share, of which only what lies on the stack is known, and the way in to them, which has kept every register they do
// not.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace reck2::blocks {

// The way in from an ordinary call of a native::Function: a stencil keeps no register, so this does, and hands over the
// frame and the script's block where preserve_none has its first two arguments (32-bit x86: the block in ebx, the frame on the
// stack). `wide`: something behind it uses xmm6 or a later one.
inline constexpr std::size_t EntranceBytes = 256;
void write_entrance(std::byte* at, const std::byte* begin, bool wide);

// Code from `begin` to `end` with `depth` bytes on the stack above its return address. Code that is in no range has none.
struct StackRange {
    std::uint32_t begin, end, depth;
};
struct Entrance {
    std::uint32_t at;
    bool wide;
};
// The system's own form of that, to lie `at` bytes behind the begin of the code. The ranges are in order, and the entrance, if
// there is one, behind them. `bytes`: of all the code.
std::vector<std::byte> frame_table(std::span<const StackRange> ranges, std::optional<Entrance> entrance, std::size_t bytes, std::size_t at);

// The system knows that table as long as this is there.
class KnownFrames {
public:
    KnownFrames(std::byte* code, std::size_t table);
    ~KnownFrames();
    KnownFrames(const KnownFrames&) = delete;
    KnownFrames& operator=(const KnownFrames&) = delete;

    bool known() const { return table_ != nullptr; }

private:
    std::byte* table_;  // null: the system refused it
};

}  // namespace reck2::blocks
