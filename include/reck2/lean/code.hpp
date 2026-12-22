#pragma once

// Lean code (docs/spec/lean-code.md): the scheduler of one graph and of every
// graph below it, spelled out as a flat list of small instructions, and the
// compiler that makes it. compile() is a pure function of the Source: it reads
// nothing else, and what it gives names behaviours, IOs and links by the
// Source's numbers only. It holds no address, no function pointer, no entry
// handle and no state, so every instance of the same graph shares it.

#include <cstdint>
#include <string>
#include <vector>

#include "reck2/lean/source.hpp"

namespace reck2::lean {

// The instructions (docs/spec/lean-code.md section 4). `r` is a register, `a`
// and `b` numbers, code positions or masks. The graph an instruction on a list
// means is the procedure's own.
enum class Op : std::uint8_t {
    Stop,         // stop: leave the executor; the code has nothing for this place
    FlagTest,     // ftst r,a,b: r = (state flags of behaviour a) & b != 0
    FlagSet,      // fset a,b: set the state bits b of behaviour a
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
    Push,         // push a: behaviour a on top of the stack
    Insert,       // insert a,b: behaviour a into the stack by its priority b (2.3)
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
// loop with one piece per behaviour the stack can hold, and
// CheckBehaviorActivity at `tail`.
struct Procedure {
    // The code of a popped behaviour, and where it goes on when its call has
    // returned. No register is live there, nor at `loop`.
    struct Sub {
        std::uint32_t behavior = 0;
        std::uint32_t pos = 0;
        std::uint32_t after = 0;

        bool operator==(const Sub&) const = default;
    };

    std::uint32_t graph = 0;  // behaviour
    // Where an Execute of the graph starts: the scan, or an optimised entry,
    // which leaves for the generic code by a branch into it.
    std::uint32_t entry = 0;
    std::uint32_t scan = 0;
    std::uint32_t loop = 0;
    std::uint32_t tail = 0;
    std::vector<Sub> subs;

    bool operator==(const Procedure&) const = default;
};

struct Code {
    std::vector<Instr> code;
    std::vector<Procedure> procedures;  // [0]: of the Source's graph
    std::uint32_t registers = 0;        // the most any procedure uses
    // What an instance has to link: an address per number the Source gives,
    // and the function of each of these blocks.
    std::vector<std::uint32_t> blocks;

    bool operator==(const Code&) const = default;
};

Code compile(const Source& source);

// The text form (section 9), for reading; nothing parses it. The records give
// the behaviours' entry numbers and names.
std::string dump(const program::Module& m, const Reading& graph, const Code& code);

}  // namespace reck2::lean
