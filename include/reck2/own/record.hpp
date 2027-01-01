#pragma once

// The scheduler state of one node, a graph or a block: its flags, its ports and, of a graph, the countdowns of its links
// and which of its children are on and which wait for a message.
// One format, wherever the record lies: alone, or among the others in the block of its root script.
//
//   header | a word per input port | a word per output port | a countdown per link | of a graph, masks of its children
//
// - The program (program.hpp) says what the node is; here is only what running it changes. A record starts as
//   init_record leaves it and has the size its shape gives; an edit that changes the shape makes another record.
// - ACTIVE and WAITSFORMESSAGE of a child are bits of its graph's masks, by the child's place in the graph's list, and
//   nowhere else. Only a node in no list, a script for one, has them in its own flags. Nodes says where (nodes.hpp).
// - Nothing in it is an address, and every field has the same width everywhere: copying the bytes moves it, saves it and
//   puts it back. Whoever moves one points the node's objects at the new place (sdk/ck).
// - What nobody can see afterwards has no place here: the order in which links wait (all that are due open their ports
//   and nothing else, whichever comes first), the stack of blocks still to run, marks for a profile.
// - A record is read through const, and its words are written through state::write (state/mark.hpp).
// - A parameter's value is not here, and neither is its "disabled" bit: blocks set that from their settings or an
//   attribute's type, only in their callbacks, and running one never changes it.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <type_traits>

#include "reck2/own/sparse_set.hpp"
#include "reck2/program/flags.hpp"
#include "reck2/state/mark.hpp"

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

struct alignas(4) Countdown {
    std::int16_t left = 1;      // CKBehaviorLink::GetActivationDelay
    std::uint16_t waiting = 0;  // 1: the graph counts it down
};

// Whether a node is on and whether it waits for a message, wherever that is said; who reads or writes it goes by these.
struct Node;
struct Bit {
    const std::uint64_t* word = nullptr;
    std::uint64_t mask = 0;

    bool on() const { return (*word & mask) != 0; }
};

struct RunBits {
    Bit active;
    Bit waiting;
    const Node* wide = nullptr;  // parent of a child in a multiword graph

    std::uint32_t word_number() const;

    void set_active(bool on) const { write(active, on); }
    void set_waiting(bool on) const { write(waiting, on); }

    static constexpr std::uint32_t Flags =
        program::behavior_flags::Active | program::behavior_flags::WaitsForMessage;
    std::uint32_t flags() const {
        return (active.on() ? program::behavior_flags::Active : 0u) |
               (waiting.on() ? program::behavior_flags::WaitsForMessage : 0u);
    }
    // Those of `flags` among Flags.
    void set(std::uint32_t flags, bool on) const {
        if ((flags & program::behavior_flags::Active) != 0)
            set_active(on);
        if ((flags & program::behavior_flags::WaitsForMessage) != 0)
            set_waiting(on);
    }

private:
    void write(const Bit& bit, bool on) const {
        const auto before = *bit.word;
        if (((before & bit.mask) != 0) == on)
            return;
        state::write(bit.word, before ^ bit.mask);
        if (wide && (before == 0) != (*bit.word == 0)) [[unlikely]]
            summarize(bit);
    }
    void summarize(const Bit& bit) const;
};

// Of up to 64 children of a graph: bit n is number n of them.
struct ChildMasks {
    static constexpr std::uint32_t Children = 64;

    std::uint64_t active = 0;
    std::uint64_t waiting = 0;  // for a message
};

struct NodeShape {
    std::uint32_t inputs = 0;
    std::uint32_t outputs = 0;
    std::uint32_t links = 0;
    std::uint32_t masks = 0;  // of a graph at least one

    bool operator==(const NodeShape&) const = default;
};

struct NodeRecord {
    std::uint64_t flags = 0;  // of RecordFlags; a whole word, as a node in no list has its RunBits here
    NodeShape shape;

    const std::uint32_t* inputs() const { return reinterpret_cast<const std::uint32_t*>(this + 1); }
    const std::uint32_t* outputs() const { return inputs() + shape.inputs; }
    const Countdown* countdowns() const { return reinterpret_cast<const Countdown*>(outputs() + shape.outputs); }
    const ChildMasks* masks() const {
        return reinterpret_cast<const ChildMasks*>(reinterpret_cast<const std::byte*>(this) + masks_at(shape));
    }

    // Offsets in a record of that shape.
    static constexpr std::size_t port_at(std::size_t n) { return sizeof(NodeRecord) + n * sizeof(std::uint32_t); }
    static constexpr std::size_t countdown_at(const NodeShape& shape, std::size_t n) {
        return port_at(std::size_t{shape.inputs} + shape.outputs) + n * sizeof(Countdown);
    }
    static constexpr std::size_t masks_at(const NodeShape& shape) {
        constexpr std::size_t Align = alignof(ChildMasks);
        return (countdown_at(shape, shape.links) + Align - 1) / Align * Align;
    }
    static constexpr std::uint64_t wide_bytes(const NodeShape& shape) {
        constexpr std::uint64_t align = alignof(ChildMasks);
        const auto ports = std::uint64_t{shape.inputs} + shape.outputs;
        const auto end = sizeof(NodeRecord) + ports * sizeof(std::uint32_t) + std::uint64_t{shape.links} * sizeof(Countdown);
        return (end + align - 1) / align * align + std::uint64_t{shape.masks} * sizeof(ChildMasks);
    }
    static constexpr std::size_t bytes(const NodeShape& shape) {
        const auto size = wide_bytes(shape);
        if (size > SIZE_MAX)
            throw std::bad_array_new_length();
        return static_cast<std::size_t>(size);
    }
};

static_assert(sizeof(NodeRecord) == 24 && alignof(NodeRecord) == 8 && std::is_trivially_copyable_v<NodeRecord>);
static_assert(sizeof(Countdown) == 4 && alignof(Countdown) == 4 && std::is_trivially_copyable_v<Countdown>);

// The record of a node nobody has run, in the NodeRecord::bytes(shape) bytes at `memory`, which are new and zero: what
// aligns the masks too, as records are compared as bytes.
inline const NodeRecord* init_record(const void* memory, const NodeShape& shape) {
    const auto* const record = static_cast<const NodeRecord*>(memory);
    state::write(record, {0, shape});
    for (std::uint32_t i = 0; i < shape.links; ++i)
        state::write(record->countdowns() + i, {});
    return record;
}

}  // namespace reck2::own
