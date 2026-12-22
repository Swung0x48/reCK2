#pragma once

// Instances and the executor (docs/spec/lean-code.md section 7).
//
// An Instance is compiled code linked to one graph of this VM: the address of
// the record behind every number the code uses, and the function of every
// block it calls. This is the state store's link; code for CK's own objects
// links to an address table of those, and runs in an executor over that table
// and CK's own block call, delayed list and stack.
//
// The executor runs linked code. It goes where a frame says to go on, to the
// end, and nothing else: it compiles nothing, asks no assumption whether it
// still holds, and reads no program entry. Where the code has nothing for a
// place it stops, and the driver (driver.hpp) goes on from there.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "reck2/interp/interpreter.hpp"
#include "reck2/lean/cache.hpp"
#include "reck2/lean/source.hpp"
#include "reck2/state/store.hpp"

namespace reck2::lean {

struct Instance {
    std::shared_ptr<const Compiled> compiled;
    Records records;                                  // by the numbers of compiled->source
    std::vector<const interp::KernelFn*> functions;  // by behaviour number; of compiled->code.blocks

    // Whether one of its records is among `records`, sorted by address.
    bool uses(std::span<const void* const> records) const;
};

Instance link(std::shared_ptr<const Compiled> compiled, Records records, interp::Interpreter& interp);

// One graph Execute in progress.
struct Frame {
    const Instance* instance = nullptr;
    const Procedure* procedure = nullptr;
    state::BehaviorRecord* graph = nullptr;
    // The continuation: where to go on once the call in progress returns.
    std::uint32_t next = StopPosition;
    program::BehaviorId child;  // the behaviour that call runs; none at the loop head
    std::int32_t pops = 0;
    std::int32_t limit = 0;  // the loop limit when the Execute began (CK reads it once)
    std::int32_t result = interp::block_result::Ok;
};

// Looks at an instance before and after each call (the check mode; driver.hpp).
class Checker {
public:
    virtual void check(const Instance& instance) = 0;

protected:
    ~Checker() = default;
};

class Executor {
public:
    explicit Executor(interp::Interpreter& interp) : interp_(interp) {}

    // The graph Executes in progress, a sub-graph's above its parent's.
    std::vector<Frame>& frames() { return frames_; }

    // Starts an Execute of `graph`, the instance's own graph.
    void start(const Instance& instance, state::BehaviorRecord& graph);

    // Runs the top frame, and those below it down to number `base`, to their
    // end; gives true, and result() is what frame `base` returned. False: it
    // stopped in the top frame, which stands after the return of
    // Frame::child, or at its loop head when there is none.
    bool run(std::size_t base) { return checker_ ? run<true>(base) : run<false>(base); }
    std::int32_t result() const { return result_; }

    std::uint64_t executes() const { return executes_; }  // Executes begun

    void set_checker(Checker* checker) { checker_ = checker; }

private:
    template <bool Check>
    bool run(std::size_t base);
    void push(const Instance& instance, const Procedure& procedure, state::BehaviorRecord& graph);
    void check_top();

    interp::Interpreter& interp_;
    std::vector<Frame> frames_;
    // No register is live across a call, so all frames share them.
    std::vector<std::uint8_t> registers_;
    std::int32_t result_ = interp::block_result::Ok;
    std::uint64_t executes_ = 0;
    Checker* checker_ = nullptr;
};

}  // namespace reck2::lean
