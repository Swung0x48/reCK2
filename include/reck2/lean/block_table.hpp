#pragma once

// The block table (docs/spec/block-table.md): what the compiler knows of a
// kind of block, one row each. A rule about one kind of block is a column
// here, never an exception elsewhere.
//
// A row speaks of the function the prototype of its GUID and version gives,
// read in the building blocks' sources at the pinned commit, and of the other
// functions of the same source it names (BlockRow::also), which the block's
// callbacks put in. A block that has any other one installed, a host's above
// all, has no row (holds_for).

#include <cstddef>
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
    Called,     // it does not ask: CKBEHAVIOR_WAITSFORMESSAGE is set on it, and the message manager opens its output
};

// Which outputs a call can open, by the input it finds active: bit i is
// output i. A block with more inputs than four does the same for the rest as
// for the fourth.
struct Opens {
    std::uint32_t idle;   // none is active: it runs again, or reads none
    std::uint32_t in[4];  // this one is

    static constexpr std::uint32_t Any = ~0u;       // every one
    static constexpr std::uint32_t Own = 1u << 31;  // the one with the input's number
    static constexpr Opens always(std::uint32_t outputs) { return {outputs, {outputs, outputs, outputs, outputs}}; }
};

namespace block {
inline constexpr std::uint8_t Local = 1u << 0;    // a local call (lean-code.md section 2): of the scripts, only its own part
inline constexpr std::uint8_t Random = 1u << 1;   // draws from the C library's rand()
inline constexpr std::uint8_t Creates = 1u << 2;  // creates or deletes CK objects
inline constexpr std::uint8_t Display = 1u << 3;  // nothing it does comes back to the game: drawing and sound only
inline constexpr std::uint8_t RunsOp = 1u << 4;   // runs the operation its own parameters name (Op); the other columns hold for the worst of them
// Its function reads inputs into variables it has not set, so an input without
// a source gives whatever the stack held: a kernel would find something else
// there. No kernel while an input has no source.
inline constexpr std::uint8_t NeedsSources = 1u << 5;
}  // namespace block

// How the block's source is compiled into printed code, for one block of a
// script (print_cpp.hpp): the kernel's file, and of it
struct SiteRow {
    const char* function = nullptr;  // the block's; nullptr: no site
    const char* fill = nullptr;      // a function that makes the prototype and fills a table in file scope as it does
    program::Guid manager = {};      // the one manager it asks the context for
    const char* manager_class = nullptr;  // ... by this class's GetManager
    // A call with an input on is an ordinary one. Its source then activates
    // scripts and reads its CKBehaviorContext again, into which the callbacks
    // CK ran have put another block: CK's own context is part of the result.
    bool at_rest = false;
    // It copies a parameter that is none of its own: an operation may be behind that, which can do anything.
    bool copies = false;
};

struct BlockRow {
    const char* name;  // the prototype's
    program::Guid guid;
    std::uint32_t version;
    std::uint32_t reads;   // world bits
    std::uint32_t writes;  // world bits
    Wait wait;
    Opens opens;
    std::uint8_t traits;  // block bits
    // The file, below the building blocks' root, whose function is compiled
    // against the views to be the block's kernel; nullptr: the block is called
    // through CK.
    const char* kernel;
    // Functions of the same source that the block's callbacks install by its
    // settings or types: every column holds for each of them too.
    std::span<const char* const> also = {};
    SiteRow site = {};
    // Of Wait::Countdown: the number of the local parameter that counts, by CK's index. A call with no input on that finds
    // it above 1 lowers it by one and does nothing else.
    std::int32_t counter = -1;
    // A function of ours that a pass may put in the block's place (blocks/changes.hpp) and that calls the block's: the file
    // reck2/blocks/stand_ins/<name>.inc, compiled behind `kernel` wherever that is. So every column holds for it too, and it
    // has a kernel and a site.
    const char* stand_in = nullptr;

    constexpr bool is(std::uint8_t trait) const { return (traits & trait) != 0; }
};

// Whether the row speaks of the function named `function`; null: the one the
// prototype gives. One nobody can name is not to be asked about.
bool holds_for(const BlockRow& row, const char* function);

// Whether a body runs the block's kernel itself (kcall, body.hpp) when it has
// `outputs` outputs. Not one that reaches other scripts (Local: having a kernel
// does not say so), not one whose output somebody else opens later (Wait::Called),
// and not one with more outputs than KernelResult has bits.
bool called_by_kernel(const BlockRow& row, std::size_t outputs);

// The outputs a call may open, output 0 the lowest bit, when the inputs whose
// bits are set in `active` are active.
std::uint64_t outputs_from(const BlockRow& row, std::uint64_t active);

// Whether a call may ask to be run again.
constexpr bool asks_again(const BlockRow& row) {
    return row.wait != Wait::None && row.wait != Wait::Called;
}

// In the order of the table; a row's place is the number instructions use.
std::span<const BlockRow> block_table();

const BlockRow* block_row(program::Guid guid, std::uint32_t version);

// The operations that go into the site of the block that runs them (RunsOp): the engine's own function, by its name in
// ParameterOperationFunctions.cpp, and what it is registered under. Which one a block runs is what its types select, so
// whoever asks compares functions, not types. One without a row runs by the block's kernel.
struct OperationRow {
    const char* function;
    program::Guid operation, result, first, second;
};
std::span<const OperationRow> operation_table();

}  // namespace reck2::lean
