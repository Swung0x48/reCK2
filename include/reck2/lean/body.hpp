#pragma once

// Bodies (docs/spec/lean-code.md section 8): the optimised code of one graph.
// Fixed when it is compiled: what follows each answer of each child. Left to
// run time: which of the children that are on comes next. A body has one
// segment per child, for when its call has returned: the tests of its outputs
// and what each fired output starts. It runs from where the script stood when
// its last Execute ended (rest.cpp) and never looks at the graph.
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
    None,
    Outside,     // a link that starts or ends at a behaviour of another graph, or a child of two graphs: every
                 // graph of the instance is refused, and what it does is news to the instances it reaches into
    Size,        // more than 64 children or own inputs, or 65535 outputs of children
    ChildTwice,  // or not what its stack can hold
    LinkStart,   // a link that starts at neither an own input nor a child's output
    LinkEnd,     // a link that ends on an own input or a child's output
    LinkLists,   // a child's output lists a link the graph does not
    Delay,       // a negative one
};
std::string_view text(Refusal refusal);

enum class BodyOp : std::uint8_t {
    Begin,      // begin: the first stack, every child that is active; goes on as next
    InputOff,   // ioff a,arc: own input a off, arc fired
    Out,        // out a,arc,b: output a is on: switch it off, arc fired; else go to b
    Want,       // want bit,a: input a of child `bit` on, the child active and, unless it is, queued
    Wake,       // wake bit,a: the same without the queue (before `begin`)
    Input,      // input a,bit: the input was number `bit` of procedure a's graph
    SelfOut,    // self a: own output a on
    Late,       // late a: delay a of the body, a link with a delay of 1, fired
    Long,       // long a: link a, with a longer one, fired
    Next,       // next: calls the child that comes next, or the tail
};

struct BodyInstr {
    BodyOp op = BodyOp::Next;
    std::uint8_t bit = 0;    // child or input number
    std::uint32_t a = 0;     // IO, link, procedure or delay number
    std::uint32_t arc = 0;   // ioff, out
    std::uint32_t skip = 0;  // out: where to go on when it is off

    bool operator==(const BodyInstr&) const = default;
};

struct Body {
    // Links that fire together: those of one own input or one child output.
    // Which arcs fired is all a body notes of TRIGGEREDTHISFRAME.
    using Arc = std::vector<std::uint32_t>;
    // The end of a link with a delay of 1, for the tail: IO, the child it
    // belongs to (None: an own output) and, for a child graph's input, its
    // procedure and number.
    struct Delay {
        std::uint32_t link = 0;
        std::uint32_t io = None;
        std::uint32_t child = None;
        std::uint32_t procedure = None;
        std::uint8_t input = 0;

        bool operator==(const Delay&) const = default;
    };

    struct Child {
        std::uint32_t behavior = 0;
        std::uint32_t procedure = None;  // of a graph
        std::int32_t priority = 0;
        std::uint32_t segment = 0;  // where it goes on when its call has returned

        bool operator==(const Child&) const = default;
    };

    Refusal refusal = Refusal::None;
    std::vector<std::uint32_t> graphs;  // the procedures of its child graphs; also of a refused one
    std::vector<BodyInstr> code;  // none of a refused one, nor what follows
    std::uint32_t begin = 0;
    std::vector<std::uint32_t> from_input;  // where it starts when own input k is on
    std::vector<std::uint32_t> inputs;      // IO of own input k: those that start a link
    std::vector<Child> children;
    bool flat = true;                       // all their priorities equal
    std::vector<Arc> arcs;                  // own inputs first
    std::vector<Delay> delays;

    bool operator==(const Body&) const = default;
};

// By procedure number; `graphs`: the behaviour of each.
std::vector<Body> make_bodies(const Source& source, const std::vector<std::uint32_t>& graphs);

}  // namespace reck2::lean
