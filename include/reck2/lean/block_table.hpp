#pragma once

// The block table (docs/spec/block-table.md): what the compiler knows of a
// kind of block, one row each. A rule about one kind of block is a column
// here, never an exception elsewhere.
//
// A row speaks of the function the prototype of its GUID and version gives,
// read in the building blocks' sources at the pinned commit. A block that has
// another one installed (a host's, or one a callback put in) has no row
// (signature_of, signature.hpp).

#include <cstdint>
#include <span>

#include "reck2/program/ids.hpp"

namespace reck2::lean {

// What a call reaches outside the scripts, as bits of BlockRow::reads and
// writes. The block's own ports and parameters go without saying (lean::reach).
//
// An operation that computes an input's value when the block reads it is NOT
// in the block's columns: operations draw random numbers, read entities and
// arrays, and some write to what they read. operations_reached (signature.hpp)
// names them; each is judged by itself, and one nobody has judged may do
// anything.
namespace world {
inline constexpr std::uint32_t Entity = 1u << 0;    // 3D and 2D entities: transforms, meshes, visibility
inline constexpr std::uint32_t Array = 1u << 1;     // data arrays
inline constexpr std::uint32_t Group = 1u << 2;     // the members of a group
inline constexpr std::uint32_t Material = 1u << 3;  // materials, textures, a mesh's texture coordinates
inline constexpr std::uint32_t Sound = 1u << 4;
inline constexpr std::uint32_t Physics = 1u << 5;
inline constexpr std::uint32_t Input = 1u << 6;     // keyboard, mouse
inline constexpr std::uint32_t Message = 1u << 7;   // the messages an object has received
inline constexpr std::uint32_t Manager = 1u << 8;   // the state of a building-block manager
inline constexpr std::uint32_t Script = 1u << 9;    // the scheduling state of other scripts
inline constexpr std::uint32_t File = 1u << 10;
inline constexpr std::uint32_t Heap = 1u << 11;     // memory of the block's own behind a pointer parameter
inline constexpr std::uint32_t Unread = ~0u;        // not read closely: anything
}  // namespace world

// Why a block that has nothing to do asks to be run again.
enum class Wait : std::uint8_t {
    None,       // it does its work in the frame
    Time,       // until so much time has passed; it adds the frame's up itself
    Countdown,  // a count of frames in a local parameter, one less a call
    Message,    // until a message comes
    Key,        // until a key changes
    Sound,      // until a sound is over
    Always,     // it works every frame until it is switched off
};

namespace block {
inline constexpr std::uint8_t Local = 1u << 0;    // a local call (lean-code.md section 2): of the scripts, only its own part
inline constexpr std::uint8_t Random = 1u << 1;   // draws from the C library's rand()
inline constexpr std::uint8_t Creates = 1u << 2;  // creates or deletes CK objects
inline constexpr std::uint8_t Display = 1u << 3;  // nothing it does comes back to the game: drawing and sound only
inline constexpr std::uint8_t RunsOp = 1u << 4;   // runs the operation its own parameters name (Op); the other columns hold for the worst of them
}  // namespace block

struct BlockRow {
    const char* name;  // the prototype's
    program::Guid guid;
    std::uint32_t version;
    std::uint32_t reads;   // world bits
    std::uint32_t writes;  // world bits
    Wait wait;
    std::uint8_t traits;  // block bits
    // The file, below the building blocks' root, whose function is compiled
    // against the views to be the block's kernel; nullptr: the block is called
    // through CK.
    const char* kernel;

    constexpr bool is(std::uint8_t trait) const { return (traits & trait) != 0; }
};

// In the order of the table; a row's place is the number instructions use.
std::span<const BlockRow> block_table();

const BlockRow* block_row(program::Guid guid, std::uint32_t version);

}  // namespace reck2::lean
