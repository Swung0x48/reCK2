#pragma once

// Bodies (docs/spec/lean-code.md section 8): the optimized code of one graph.
// Fixed when it is compiled: what follows each answer of each child. Left to
// run time: which of the children that are on comes next. A body has one
// segment per child, for when its call has returned: the tests of its outputs
// and what each fired output starts. A child the block table lets it call by its
// kernel (called_by_kernel) hands over which outputs it opened, and its segment
// tests that instead of the ports. It runs from where the script stood when
// its last Execute ended (rest.hpp) and never looks at the graph.
//
// Every call is taken as unknown: what it can read is in the store before it,
// and its own scheduling state is read again after it. What a body leaves
// owed, and how it is written out so that the generic code goes on, is in
// executor.hpp.
//
// make_bodies() is a part of compile(): a pure function of the Source.

#include <cstdint>
#include <string_view>
#include <vector>

#include "reck2/lean/source.hpp"

namespace reck2::lean {

// Why a graph has no body and always runs the generic code.
enum class Refusal : std::uint8_t {
    No,
    Outside,     // a link that starts or ends at a behavior of another graph, or a child of two graphs: every
                 // graph of the instance is refused, and what it does is news to the instances it reaches into
    Size,        // more than 64 children, or 65535 own inputs and outputs of children
    Shape,       // a child twice, or not what its stack can hold; a link that starts at neither an own input nor
                 // a child's output, that ends on one of those, that only the output lists; a negative delay
};
std::string_view text(Refusal refusal);

enum class BodyOp : std::uint8_t {
    Begin,      // begin: the first stack, every child that is active; goes on as next
    Test,       // test a,b: own input a is off: go to b
    Out,        // out a,arc,b: own input or output a is on: switch it off, arc fired; else go to b
    Opened,     // opened bit,arc,b: the kernel call just made opened output number `bit`: arc fired; else go to b
    Want,       // want bit,a: input a of child `bit` on, the child active and, unless it is, queued
    Wake,       // wake bit,a: the same without the queue (before `begin`)
    Input,      // input bit: child `bit`, a graph, has an input on that starts a link
    SelfOut,    // self a: own output a on
    Late,       // late a: delay a of the body, a link with a delay of 1, fired
    Long,       // long a: the same of one with a longer delay
    Next,       // next: calls the child that comes next, or the tail
};

struct BodyInstr {
    BodyOp op = BodyOp::Next;
    std::uint8_t bit = 0;    // child number; opened: output number
    std::uint32_t a = 0;     // IO or delay number
    std::uint32_t arc = 0;   // out, opened
    std::uint32_t skip = 0;  // test, out, opened: where to go on when it is off

    bool operator==(const BodyInstr&) const = default;
};

struct Body {
    // Links that fire together: those of one own input or one child output.
    // Which arcs fired is all a body notes of TRIGGEREDTHISFRAME.
    using Arc = std::vector<std::uint32_t>;
    // The end of a link with a delay, for the tail: IO, the child it belongs to
    // (None: an own output), and whether it is what Input says.
    struct Delay {
        std::uint32_t link = 0;
        std::uint32_t io = None;
        std::uint32_t child = None;
        bool input = false;

        bool operator==(const Delay&) const = default;
    };

    struct Child {
        std::uint32_t behavior = 0;
        std::uint32_t procedure = None;  // of a graph
        std::int32_t priority = 0;
        std::uint32_t segment = 0;  // where it goes on when its call has returned
        bool kernel = false;        // called by its kernel: the segment begins with an `opened` per output

        bool operator==(const Child&) const = default;
    };

    Refusal refusal = Refusal::No;
    std::vector<std::uint32_t> graphs;  // the procedures of its child graphs; also of a refused one
    std::vector<BodyInstr> code;  // none of a refused one, nor what follows
    std::uint32_t scan = 0;   // where it starts when an own input is on
    std::uint32_t begin = 0;  // ... when none is
    std::vector<std::uint32_t> inputs;  // the own inputs that start a link
    std::vector<Child> children;
    bool flat = true;                       // all their priorities equal
    std::vector<Arc> arcs;                  // own inputs first
    std::vector<Delay> delays;

    bool wide_outputs = false;

    // Eligibility for the compact native walk, independent of whether the graph has a body.
    bool compact() const {
        return children.size() <= own::ChildMasks::Children && delays.size() <= own::SparseSet::Width &&
               arcs.size() <= UINT16_MAX && !wide_outputs;
    }

    bool operator==(const Body&) const = default;
};

// By procedure number; `graphs`: the behavior of each.
std::vector<Body> make_bodies(const Source& source, const std::vector<std::uint32_t>& graphs);

}  // namespace reck2::lean
