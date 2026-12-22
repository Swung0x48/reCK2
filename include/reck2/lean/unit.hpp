#pragma once

// Lean code (docs/spec/lean-code.md): the scheduler of one root script at
// one structure version, spelled out per graph as a flat list of small
// instructions on the state store. A unit holds one procedure per graph;
// lowering makes it from the program; the runner (runner.hpp) executes it as
// tier 1, in step with tier 0.
//
// What a unit refers to in the program is in its row tables only: an
// instruction names rows, a row names an entry by its handle and carries the
// program constants lowering copied (a behaviour's priority, a link's
// initial delay). Lowering takes only entries whose edits raise the root's
// structure version, so the constants hold as long as that version does.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <variant>
#include <vector>

#include "reck2/program/ids.hpp"
#include "reck2/program/program.hpp"
#include "reck2/value/values.hpp"

namespace reck2::lean {

// The instructions (docs/spec/lean-code.md section 4). `r` is a register,
// `a` a row or a code position, `b` a mask. The graph an instruction on a
// list means is always the procedure's own.
enum class Op : std::uint8_t {
    FlagTest,     // ftst r,a,b: r = (state flags of behaviour row a) & b != 0
    FlagSet,      // fset a,b: set the state bits b of behaviour row a
    FlagClear,    // fclr a,b: clear them
    IoGet,        // iget r,a: r = IO row a is active
    IoSet,        // iset a
    IoClear,      // iclr a
    LinkSet,      // lset a,b: set bits b of link row a's m_OldFlags
    LinkClear,    // lclr a,b
    Queue,        // queue a: the delayed branch of link row a (ck-scheduling.md 2.6)
    Delayed,      // delayed: the delayed-list walk of CheckBehaviorActivity (2.5)
    DelayedAny,   // dany r: r = the delayed list is not empty
    StackClear,   // sclear
    Push,         // push a: behaviour row a on top of the stack
    Insert,       // insert a: behaviour row a into the stack by priority (2.3)
    Pop,          // pop a: see Runner; a is the tail's position
    Branch,       // br a
    BranchTrue,   // brt r,a
    BranchFalse,  // brf r,a
    Call,         // call a: Interpreter::execute of behaviour row a (in a tree, b: the recipe a hand-back writes)
    Ret,          // ret
    // Path code only (section 12): a tree's code, never a unit's.
    GuardFlags,   // gflags a,b,r: (state flags of behaviour row a) & b == r
    GuardIo,      // gio a,r: IO row a is active == (r != 0)
    GuardLink,    // glink a,r: link row a's countdown (low 16 bits of r) and in-the-delayed-list bit (bit 16)
    GuardList,    // glist a: the delayed list == the tree's constant list a
    GuardLimit,   // glimit r: the loop limit >= r
    OnFail,       // onfail a: a failing guard from here leaves through exit a
    StackPop,     // spop: count a pop of the stack's top (known; the stack itself is written by recipes)
    Exit,         // exit a: back to the generic code at exit a's position, after its recipe
    Put,          // put a: write the tree's recipe a, held-back scheduler writes (section 14)
};

struct Instr {
    Op op = Op::Ret;
    std::uint32_t r = 0;
    std::uint32_t a = 0;
    std::uint32_t b = 0;
};

struct BehaviorRow {
    program::BehaviorId id;
    std::int32_t priority = 0;
};

struct IoRow {
    program::IoId id;
};

struct LinkRow {
    program::LinkId id;
    std::int16_t initial_delay = 0;
};

// The code that runs a popped behaviour: where `pop` goes for it. `local`:
// the call is a local call (section 2): a block a signature row covers, or a
// local sub-graph (closed, and every behaviour below it a local block or a
// local sub-graph).
struct SubLabel {
    std::uint32_t row = 0;  // behaviour row
    std::uint32_t pos = 0;
    bool local = false;
};

// One graph's lean code: the scan of CheckIOsActivation and the first stack
// at `scan` (the entry), one SubLabel per behaviour the stack can hold, and
// CheckBehaviorActivity at `tail`.
// `closed`: the graph is closed (section 2, definition 3), so paths may be
// built for it.
struct Procedure {
    std::uint32_t graph = 0;  // behaviour row
    std::uint32_t scan = 0;
    std::uint32_t tail = 0;
    std::uint32_t registers = 0;
    std::vector<SubLabel> subs;
    bool closed = false;
};

struct Unit {
    program::BehaviorId root;
    std::uint32_t version = 0;  // the root's structure version at lowering
    std::vector<BehaviorRow> behaviors;
    std::vector<IoRow> ios;
    std::vector<LinkRow> links;
    std::vector<Instr> code;            // the procedures' code, one after the other in their order
    std::vector<Procedure> procedures;  // [0] is the root's
};

// Why lowering leaves a root on tier 0: the refusal table
// (docs/spec/lean-code.md section 6), one named rule per reason.
enum class Refusal : std::uint8_t {
    // An entry the scheduler can reach that an edit can change without
    // raising this root's structure version (raises_root_version in
    // lower.cpp).
    OutsideVersion,
};
inline constexpr std::size_t RefusalCount = 1;
inline constexpr std::array<std::string_view, RefusalCount> RefusalNames = {
    "entry outside the root's structure version",
};

// Lowers the root script `root`, a live graph (kind Graph, no USEFUNCTION),
// at its current structure version. `values` answers which calls are local
// (lean::local_block reads Op's operation from the store) and gives the
// delayed lists the closed graphs go by.
std::variant<Unit, Refusal> lower(const program::Module& m, const value::Values& values, program::BehaviorId root);

}  // namespace reck2::lean
