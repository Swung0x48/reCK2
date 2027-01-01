#pragma once

// Where the state of one script lies in its block (own/nodes.hpp packs it there): offsets, the same for every script with
// the same Source.
//
//   the nodes' records, in the order they run
//
// and where in the scratch memory of its code what is left to do lies:
//
//   header | a queue per procedure
//
// - A record is the one state format (own/record.hpp); ports, countdowns and the masks of a graph's children are words
//   inside the records, and all code works on them there.
// - The header and the queues are printed code's, and no state: between two Executes nobody reads them. The sizes are those
//   of the records printed code is compiled against.
// - No value lies here. One of a fixed size has a place in an arena for as long as it lives (own/value.hpp); one that is
//   an address or owns memory has its own allocation, and code reads where through the parameter at each use; a
//   kernel's table has its address until it is told of another (blocks/kernels.hpp). So copying the block copies no
//   address.

#include <cstdint>
#include <span>
#include <vector>

#include "reck2/lean/source.hpp"

namespace reck2::lean {

struct Layout {
    static constexpr std::uint32_t HeaderBytes = 16;
    static constexpr std::uint32_t QueueBytes = 96;

    std::vector<std::uint32_t> records;  // by behavior; None: another script's, or not in a children list
    std::vector<std::uint32_t> graphs;   // by procedure: the masks of its children, in its record
    std::vector<std::uint32_t> queues;   // in the scratch memory
    std::uint32_t scratch = 0;           // its bytes
    std::uint32_t bytes = 0;  // 0: no layout, the host does not own the state

    // Of a port's word and a link's countdown; None: not in this block.
    std::uint32_t port(const Source& source, std::uint32_t io) const;
    std::uint32_t countdown(const Source& source, std::uint32_t link) const;

    bool operator==(const Layout&) const = default;
};

// `graphs`: the behavior of each procedure. A pure function of the Source, a part of outline_of().
Layout make_layout(const Source& source, std::span<const std::uint32_t> graphs);

}  // namespace reck2::lean
