#pragma once

// The compiler's input (docs/spec/lean-code.md section 3): one graph with
// every graph below it, as its scheduler reads them, in numbers of its own.
// Behaviours, IOs and links are numbered in the order the front end meets
// them; nothing here says which entries, objects or addresses they are, and
// nothing is state. So a Source is the whole key of its compiled code: two
// that are equal compile to the same code, whichever scripts they came from.
// The front end (reader.hpp) makes it.

#include <cstdint>
#include <string>
#include <vector>

#include "reck2/program/ids.hpp"

namespace reck2::lean {

inline constexpr std::uint32_t None = 0xFFFFFFFF;

struct Options {
    // Make no bodies (body.hpp), only the generic code.
    bool generic_only = false;
    // Which set of block functions the host runs, by a number of its own: the
    // same function may work differently under another set (hosts/unwatched).
    std::uint32_t blocks = 0;

    bool operator==(const Options&) const = default;
};

struct Source {
    // Which function a block holds, named across programs: by what the block
    // table (block_table.hpp) finds its row by, the prototype and, for a
    // function a callback put in, the name the row lists (BlockRow::also);
    // empty: the prototype's own. One that no row lists has a number of its
    // host's instead, and is always opaque. All zero: none.
    struct Function {
        program::Guid prototype;
        std::uint32_t version = 0;
        std::string name;
        std::uint32_t host = 0;

        bool operator==(const Function&) const = default;
    };
    struct Behavior {
        bool graph = false;  // Execute runs it as a graph; else as a block
        std::int32_t priority = 0;
        Function function;
        std::vector<std::uint32_t> outputs;  // IOs; of a behaviour some graph here can run
        // Of a graph here:
        std::vector<std::uint32_t> links;
        std::vector<std::uint32_t> children;
        // What its stack can hold: the children, then what their links queue,
        // then what the caller said is there although no list leads to it
        // (read(), `queued`), each once.
        std::vector<std::uint32_t> subs;

        bool operator==(const Behavior&) const = default;
    };
    struct Io {
        std::uint32_t owner = None;
        bool input = false;
        std::vector<std::uint32_t> links;  // in the port's own order; of an output in some `outputs`

        bool operator==(const Io&) const = default;
    };
    struct Link {
        std::uint32_t start = None;  // IOs
        std::uint32_t end = None;
        std::int16_t delay = 0;

        bool operator==(const Link&) const = default;
    };

    std::vector<Behavior> behaviors;  // [0]: the graph the code is for
    std::vector<Io> ios;
    std::vector<Link> links;
    Options options;

    bool operator==(const Source&) const = default;
};

}  // namespace reck2::lean
