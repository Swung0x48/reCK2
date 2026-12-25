#pragma once

// The scheduler state of one node, a graph or a block: its flags, its ports and, of a graph, the countdowns of its links.
// One format, wherever the record lies: alone, or among the others in the block of its root script.
//
//   header | a word per input port | a word per output port | a countdown per link
//
// - The program (program.hpp) says what the node is; here is only what running it changes. A record starts as
//   init_record leaves it and has the size its shape gives; an edit that changes the shape makes another record.
// - Nothing in it is an address, and every field has the same width everywhere: copying the bytes moves it, saves it and
//   puts it back. Whoever moves one points the node's objects at the new place (sdk/ck).
// - What nobody can see afterwards has no place here: the order in which links wait (all that are due open their ports
//   and nothing else, whichever comes first), the stack of blocks still to run, marks for a profile.
// - A parameter's value is not here, and neither is its "disabled" bit: blocks set that from their settings or an
//   attribute's type, only in their callbacks, and running one never changes it.

#include <cstddef>
#include <cstdint>
#include <new>
#include <type_traits>

#include "reck2/program/flags.hpp"

namespace reck2::own {

// A port's word holds the spec's own bit of an active port (CK_BEHAVIORIO_ACTIVE) and nothing else. Block kernels reach
// it by address (blocks/link.hpp).
inline constexpr std::uint32_t PortActive = program::object_flags::IoActive;

// The flags a record holds: those that decide what runs, and LaunchedOnce, by which CKBehavior::Activate tells what was
// never reset. The other bits of behavior_flags::StateMask are bookkeeping nobody outside the scheduler reads.
// ExecutedLastFrame only the reference interpreter keeps, in the same word; the engine leaves it zero. Reserved0 is there
// while a block waits in its graph's stack, and stays where the limit on loops ends the graph's frame, as in the
// original. All other bits are the program's.
inline constexpr std::uint32_t RecordFlags =
    program::behavior_flags::Active | program::behavior_flags::WaitsForMessage |
    program::behavior_flags::ActivateNextFrame | program::behavior_flags::DeactivateNextFrame |
    program::behavior_flags::ResetNextFrame | program::behavior_flags::Skipped |
    program::behavior_flags::LaunchedOnce;

struct Countdown {
    std::int16_t left = 1;      // CKBehaviorLink::GetActivationDelay
    std::uint16_t waiting = 0;  // 1: the graph counts it down
};

// Whether a node is on and whether it waits for a message are bits of a word; who reads or writes them goes by these.
struct Bit {
    std::uint32_t* word = nullptr;
    std::uint32_t mask = 0;

    bool on() const { return (*word & mask) != 0; }
    void set(bool on) const { *word = on ? *word | mask : *word & ~mask; }
};
struct RunBits {
    Bit active;   // ACTIVE
    Bit waiting;  // WAITSFORMESSAGE

    static constexpr std::uint32_t Flags =
        program::behavior_flags::Active | program::behavior_flags::WaitsForMessage;
    std::uint32_t flags() const {
        return (active.on() ? program::behavior_flags::Active : 0u) |
               (waiting.on() ? program::behavior_flags::WaitsForMessage : 0u);
    }
    // Those of `flags` among Flags.
    void set(std::uint32_t flags, bool on) const {
        if ((flags & program::behavior_flags::Active) != 0)
            active.set(on);
        if ((flags & program::behavior_flags::WaitsForMessage) != 0)
            waiting.set(on);
    }
};

struct NodeShape {
    std::uint32_t inputs = 0;
    std::uint32_t outputs = 0;
    std::uint32_t links = 0;

    bool operator==(const NodeShape&) const = default;
};

struct NodeRecord {
    std::uint32_t flags = 0;  // of RecordFlags
    NodeShape shape;

    std::uint32_t* inputs() { return reinterpret_cast<std::uint32_t*>(this + 1); }
    std::uint32_t* outputs() { return inputs() + shape.inputs; }
    Countdown* countdowns() { return reinterpret_cast<Countdown*>(outputs() + shape.outputs); }

    static constexpr std::size_t bytes(const NodeShape& shape) {
        return sizeof(NodeRecord) + (std::size_t{shape.inputs} + shape.outputs) * sizeof(std::uint32_t) +
               shape.links * sizeof(Countdown);
    }
};

static_assert(sizeof(NodeRecord) == 16 && alignof(NodeRecord) == 4 && std::is_trivially_copyable_v<NodeRecord>);
static_assert(sizeof(Countdown) == 4 && alignof(Countdown) <= 4 && std::is_trivially_copyable_v<Countdown>);

// The record of a node nobody has run, in the NodeRecord::bytes(shape) bytes at `memory`.
inline NodeRecord* init_record(void* memory, const NodeShape& shape) {
    auto* const record = new (memory) NodeRecord{0, shape};
    for (std::uint32_t i = 0; i < shape.inputs + shape.outputs; ++i)
        new (record->inputs() + i) std::uint32_t{0};
    for (std::uint32_t i = 0; i < shape.links; ++i)
        new (record->countdowns() + i) Countdown{};
    return record;
}

}  // namespace reck2::own
