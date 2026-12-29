#pragma once

// Lean code (docs/spec/lean-code.md): the scheduler of one graph and of every
// graph below it, spelled out as a flat list of small instructions, and the
// compiler that makes it. compile() is a pure function of the Source: it reads
// nothing else, and what it gives names behaviors, IOs and links by the
// Source's numbers only. It holds no address, no function pointer, no entry
// handle and no state, so every instance of the same graph shares it.

#include <cstdint>
#include <vector>

#include "reck2/lean/body.hpp"
#include "reck2/lean/layout.hpp"
#include "reck2/lean/source.hpp"

namespace reck2::lean {

// The instructions (docs/spec/lean-code.md section 4). `r` is a register, `a`
// and `b` numbers, code positions or masks. The graph an instruction on a list
// means is the procedure's own.
enum class Op : std::uint8_t {
    Stop,         // stop: leave the executor; the code has nothing for this place
    FlagTest,     // ftst r,a,b: r = (state flags of behavior a) & b != 0
    FlagSet,      // fset a,b: set the state bits b of behavior a
    FlagClear,    // fclr a,b: clear them
    IoGet,        // iget r,a: r = IO a is active
    IoSet,        // iset a
    IoClear,      // iclr a
    LinkSet,      // lset a,b: set bits b of link a's m_OldFlags
    LinkClear,    // lclr a,b
    Queue,        // queue a: the delayed branch of link a (ck-scheduling.md 2.6)
    Delayed,      // delayed: the delayed-list walk of CheckBehaviorActivity (2.5)
    DelayedAny,   // dany r: r = the delayed list is not empty
    StackClear,   // sclear
    Push,         // push a: behavior a on top of the stack
    Insert,       // insert a,b: behavior a into the stack by its priority b (2.3)
    Pop,          // pop a: the loop head (2.1, 2.4); a is the tail's position
    Branch,       // br a
    BranchTrue,   // brt r,a
    BranchFalse,  // brf r,a
    CallBlock,    // callb a: Execute of block a
    CallGraph,    // callg a,b: Execute of graph a, whose code is procedure b
    Ret,          // ret
};

struct Instr {
    Op op = Op::Stop;
    std::uint32_t r = 0;
    std::uint32_t a = 0;
    std::uint32_t b = 0;

    bool operator==(const Instr&) const = default;
};

// The code's first instruction is a Stop: a continuation raised to the driver
// goes there.
inline constexpr std::uint32_t StopPosition = 0;

// One graph's code: the scan of CheckIOsActivation and the first stack, the
// loop with one piece per behavior the stack can hold, and
// CheckBehaviorActivity at `tail`.
struct Procedure {
    // The code of a popped behavior, and where it goes on when its call has
    // returned. No register is live there, nor at `loop`.
    struct Sub {
        std::uint32_t behavior = 0;
        std::uint32_t pos = 0;
        std::uint32_t after = 0;

        bool operator==(const Sub&) const = default;
    };

    std::uint32_t graph = 0;  // behavior
    std::uint32_t scan = 0;  // where an Execute of the graph starts
    std::uint32_t loop = 0;
    std::uint32_t tail = 0;
    std::vector<Sub> subs;

    bool operator==(const Procedure&) const = default;
};

// What a graph's children are by the way they wait, bit n its child n: whether a script only waits is read off this
// and the masks of what is on (GraphRunner::waits).
struct Resting {
    std::uint64_t message = 0;    // Wait::Message: with no message there and no input on, a call does nothing
    std::uint64_t busy = ~std::uint64_t{0};  // an active bit here rules out sleep
    std::uint64_t graphs = 0;

    bool operator==(const Resting&) const = default;
};

// What is asked of a script whatever runs it: how its graphs are numbered, and where its state lies. A script that has
// native code needs no more than this, and is not compiled (Compiled::code, cache.hpp).
struct Outline {
    struct Child {
        std::uint32_t behavior = 0;
        std::uint32_t procedure = None;  // of a graph

        bool operator==(const Child&) const = default;
    };
    struct Graph {
        std::uint32_t behavior = 0;
        std::vector<Child> children;  // in the order of the masks
        Resting first;  // all a compact graph needs
        std::vector<Resting> more;

        const Resting& resting(std::uint32_t n) const {
            const auto word = n / own::ChildMasks::Children;
            return word ? more[word - 1] : first;
        }

        bool operator==(const Graph&) const = default;
    };

    std::vector<Graph> graphs;  // by procedure number; [0]: the Source's
    // What an instance has to link: an address per number the Source gives,
    // and the function of each of these blocks.
    std::vector<std::uint32_t> blocks;
    Layout layout;  // of the script's block; with Options::owned

    bool operator==(const Outline&) const = default;
};

// Which child of which graph, by its number and the graph's procedure. Each number has eight bytes to itself for MSVC
// 14.52 (19.52.37032, /O2): of a pair of eight bytes in one register, Executor::write_out_native took the whole register
// for the graph's number as an index, the child's number in its upper half, and read 16 GB behind the array.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324)  // padded on purpose
#endif
struct ChildAt {
    alignas(8) std::uint32_t graph = None;
    alignas(8) std::uint32_t child = None;

    bool operator==(const ChildAt&) const = default;
};
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

struct Code {
    std::vector<Instr> code;
    std::vector<Procedure> procedures;  // [0]: of the Source's graph
    std::vector<ChildAt> parent;         // by behavior, for a native leave or fault
    std::vector<Body> bodies;           // by procedure; none with Options::generic_only
    std::uint32_t registers = 0;        // the most any procedure uses

    bool operator==(const Code&) const = default;
};

// Both are pure functions of the Source, and number its graphs alike.
Outline outline_of(const Source& source);
Code compile(const Source& source);

}  // namespace reck2::lean
