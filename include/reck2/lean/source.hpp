#pragma once

// The compiler's input (docs/spec/lean-code.md section 3): one graph with
// every graph below it, as its scheduler reads them, in numbers of its own.
// Behaviors, IOs and links are numbered in the order the front end meets
// them; nothing here says which entries, objects or addresses they are, and
// nothing is state. Of a host that owns the scripts' state it says too which place
// in its record each port and link has. So a Source is the whole key of its compiled code: two
// that are equal compile to the same code, whichever scripts they came from.
// The front end (reader.hpp) makes it.

#include <cstdint>
#include <string>
#include <vector>

#include "reck2/own/record.hpp"
#include "reck2/program/ids.hpp"

namespace reck2::lean {

inline constexpr std::uint32_t None = 0xFFFFFFFF;

struct Options {
    // Make no bodies (body.hpp), only the generic code.
    bool generic_only = false;
    // Blocks may have a kernel linked. Without: a body calls every block in the
    // ordinary way and does not ask.
    bool kernels = true;
    // The host owns the scripts' state (own/own_host.hpp): the code comes with
    // the layout of their block, and leaves out the marks of links that fired,
    // which nobody reads there.
    bool owned = false;
    // Exercise the indexed scheduler even on a compact script. Such scripts have no native lowering yet.
    bool wide = false;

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
        std::vector<std::uint32_t> outputs;  // IOs; of a behavior some graph here can run
        // Of a graph here:
        std::vector<std::uint32_t> links;
        std::vector<std::uint32_t> children;
        // What its stack can hold: the children, then what their links queue,
        // then what the caller said is there although no list leads to it
        // (read(), `queued`), each once.
        std::vector<std::uint32_t> subs;
        own::NodeShape shape;  // of its record; with Options::owned

        bool operator==(const Behavior&) const = default;
    };
    struct Io {
        std::uint32_t owner = None;
        bool input = false;
        std::vector<std::uint32_t> links;  // in the port's own order; of an output in some `outputs`
        // With Options::owned: which of the port words in the owner's record is
        // its; None: none of them.
        std::uint32_t place = None;

        bool operator==(const Io&) const = default;
    };
    struct Link {
        std::uint32_t start = None;  // IOs
        std::uint32_t end = None;
        std::int16_t delay = 0;
        // With Options::owned: whose record its countdown lies in, and which it
        // is there.
        std::uint32_t graph = None;
        std::uint32_t place = None;

        bool operator==(const Link&) const = default;
    };

    std::vector<Behavior> behaviors;  // [0]: the graph the code is for
    std::vector<Io> ios;
    std::vector<Link> links;
    Options options;

    bool operator==(const Source&) const = default;
};

}  // namespace reck2::lean
