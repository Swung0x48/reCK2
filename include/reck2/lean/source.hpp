#pragma once

// The compiler's input (docs/spec/lean-code.md section 3): one graph with
// every graph below it, as its scheduler reads them, in numbers of its own.
// Behaviours, IOs and links are numbered in the order the front end meets
// them; nothing here says which entries, objects or addresses they are, and
// nothing is state. So a Source is the whole key of its compiled code: two
// that are equal compile to the same code, whichever scripts they came from.
//
// The front end read() makes it from the records of the state store, which
// hold the program as CK's objects do (addresses instead of handles), and
// gives the records in the same numbering: the address table of the instance.

#include <cstdint>
#include <span>
#include <vector>

#include "reck2/program/ids.hpp"
#include "reck2/program/program.hpp"
#include "reck2/state/store.hpp"

namespace reck2::lean {

inline constexpr std::uint32_t None = 0xFFFFFFFF;

struct Options {
    // Make no optimised entries, only the generic code. No pass makes any yet,
    // so today both values give the same code.
    bool generic_only = false;

    bool operator==(const Options&) const = default;
};

struct Source {
    // Which function a block holds, named across programs: its prototype's own
    // (by which the block table, signatures.cpp, finds its row) or a host
    // function by its declared number, which is always opaque. All zero: none.
    struct Function {
        program::Guid prototype;
        std::uint32_t version = 0;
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

// The records behind a Source's numbers.
struct Records {
    std::vector<state::BehaviorRecord*> behaviors;
    std::vector<state::IoRecord*> ios;
    std::vector<state::LinkRecord*> links;

    bool operator==(const Records&) const = default;
};

struct Reading {
    Source source;
    Records records;
};

// Reads `graph`, a record that runs as a graph. `queued`: behaviours its code
// must be able to go on from besides those its lists lead to, for an Execute
// that is continued in the middle (what is on its stack, the child that just
// returned). `m` only names the prototypes.
Reading read(const program::Module& m, state::BehaviorRecord& graph, std::span<state::BehaviorRecord* const> queued,
             Options options);

}  // namespace reck2::lean
