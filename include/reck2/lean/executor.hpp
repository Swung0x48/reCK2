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
//
// A graph runs its body (body.hpp) from its Rest, which the end of its last
// Execute stored, whichever code ran. A graph's Rest is one of: Body, the body
// starts from what the Rest says; Generic, the generic code runs, because
// something is left over that no body starts from, or there is no body; Look,
// read it from the store at the next Execute (rest.cpp), which is for a graph
// that never ran and for one that somebody else has written since. An Execute
// inside another one stores nothing.
//
// What a body owes the store:
// - between Executes, TRIGGEREDTHISFRAME of the links that fired in the last
//   one: `fired`, by arc.
// - inside one, that, the stack with its RESERVED0 bits, and the fired links
//   with a delay of 1 (the delayed list, IN_DELAYED_LIST, the countdown), but
//   for those before a longer one. Written out, the frame goes on in the
//   generic code at the same place.
// It is written out when somebody looks or writes (state::ChangeListener).

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "reck2/interp/interpreter.hpp"
#include "reck2/lean/cache.hpp"
#include "reck2/lean/source.hpp"
#include "reck2/state/store.hpp"

namespace reck2::lean {

// Where a graph stands between two Executes.
struct Rest {
    enum class Start : std::uint8_t { Look, Body, Generic };
    // TRIGGEREDTHISFRAME of the graph's links: those of `fired`, not in the
    // store yet; the same, in the store; any, made by others than the body.
    enum class Marks : std::uint8_t { Owed, Written, Any };

    Start start = Start::Look;
    Marks marks = Marks::Any;
    std::uint64_t active = 0;   // the children that are ACTIVE
    std::uint64_t waiting = 0;  // ... that wait for a message
    bool input = false;         // an own input is on that starts a link
};

// A body with the addresses of its records in place of their numbers.
struct LinkedBody {
    struct Instr {
        BodyOp op = BodyOp::Next;
        std::uint8_t bit = 0;
        std::uint16_t arc = 0;
        std::uint32_t skip = 0;  // test, out; late: the delay's number
        void* at = nullptr;      // the IoRecord or LinkRecord of `a`, the LinkedBody of child `bit`
    };
    struct Child {
        state::BehaviorRecord* record = nullptr;
        const interp::KernelFn* function = nullptr;  // of a block
        LinkedBody* graph = nullptr;                 // of a graph
        std::int32_t priority = 0;
        std::uint32_t segment = 0;
    };

    Rest rest;
    std::vector<Instr> code;
    std::vector<Child> children;
    std::vector<std::uint64_t> fired;  // a bit per arc
    // The links that were in the delayed list at the last tail, by number of
    // Body::delays: the walk marks them in the store, the next start takes it
    // back.
    std::vector<std::uint32_t> walked;
    const Body* body = nullptr;
    std::uint32_t procedure = 0;
};

struct Instance {
    std::shared_ptr<const Compiled> compiled;
    Records records;                                  // by the numbers of compiled->source
    std::vector<const interp::KernelFn*> functions;  // by behaviour number; of compiled->code.blocks
    std::vector<LinkedBody> bodies;                   // by procedure
    // Another instance keeps Rests of the same records: this one always runs
    // the generic code, and each Execute is news to that one.
    bool shared = false;

    // Whether one of its records is among `records`, sorted by address.
    bool uses(std::span<const void* const> records) const;
};

Instance link(std::shared_ptr<const Compiled> compiled, Records records, interp::Interpreter& interp);

// One graph Execute in progress.
struct Frame {
    Frame() {}  // leaves `queue` as it is

    Instance* instance = nullptr;
    LinkedBody* linked = nullptr;
    const Procedure* procedure = nullptr;
    state::BehaviorRecord* graph = nullptr;
    // The continuation: where to go on once the call in progress returns; in
    // the body's code while `body`.
    std::uint32_t next = StopPosition;
    program::BehaviorId child;  // the behaviour that call runs; none at the loop head
    std::int32_t pops = 0;
    std::int32_t limit = 0;  // the loop limit when the Execute began (CK reads it once)
    std::int32_t result = interp::block_result::Ok;

    // Of a body, complete whenever something else runs. What the stack holds
    // is `queue`, its top last, above the children of `first`, the lowest on
    // top; `queued` are those in `queue`.
    bool body = false;
    std::uint8_t child_number = 0;  // of `child`
    std::uint8_t depth = 0;         // of `queue`
    std::uint32_t late = 0;         // where its fired links with a delay of 1 begin in Executor::late_
    std::uint64_t first = 0;
    std::uint64_t queued = 0;
    std::uint64_t active = 0;   // as in Rest, now
    std::uint64_t waiting = 0;
    std::uint8_t queue[64];
};

// How often the generic code ran a graph that has a body, and why.
struct Generic {
    std::uint64_t looks = 0;      // starts that looked, whichever way they went on
    std::uint64_t not_ready = 0;  // something was left over that no body starts from
    std::uint64_t refused = 0;    // no body
    std::uint64_t called = 0;     // called by generic code, shared or nested
    std::uint64_t written_out = 0;  // bodies that went on in the generic code

    std::uint64_t executes() const { return not_ready + refused + called + written_out; }
    Generic& operator+=(const Generic& o) {
        looks += o.looks;
        not_ready += o.not_ready;
        refused += o.refused;
        called += o.called;
        written_out += o.written_out;
        return *this;
    }
    friend Generic operator-(const Generic& a, const Generic& b) {
        return {a.looks - b.looks, a.not_ready - b.not_ready, a.refused - b.refused, a.called - b.called,
                a.written_out - b.written_out};
    }
};

class Executor {
public:
    // Looks at an instance before and after each call (the check mode; driver.hpp).
    using Check = std::function<void(const Instance&)>;

    explicit Executor(interp::Interpreter& interp) : interp_(interp) {}

    // The graph Executes in progress, a sub-graph's above its parent's.
    std::vector<Frame>& frames() { return frames_; }
    const std::vector<Frame>& frames() const { return frames_; }

    // Starts an Execute of `graph`, the instance's own graph. `generic`: runs
    // no body.
    void start(Instance& instance, state::BehaviorRecord& graph, bool generic);

    // Runs the top frame, and those below it down to number `base`, to their
    // end; gives true, and result() is what frame `base` returned. False: it
    // stopped in the top frame, which stands after the return of
    // Frame::child, or at its loop head when there is none.
    bool run(std::size_t base) { return check_ ? run<true>(base) : run<false>(base); }
    std::int32_t result() const { return result_; }

    std::uint64_t executes() const { return executes_; }  // Executes begun

    const Generic& generic() const { return generic_; }

    // Writes what an instance owes; its bodies in progress go on in the generic
    // code.
    void write_out(Instance& instance);
    // The same, and nothing is known of where its graphs stand.
    void forget(Instance& instance);

    void set_check(Check check) { check_ = std::move(check); }
    // For tests, in the check mode: every n-th place a body can be left at is
    // one it is left at; 0: none.
    void set_leave_every(std::uint64_t n) { leave_every_ = n; }
    // Of the check mode, since asked last: how often a look at the store
    // contradicted a Rest, or a body in progress after a call.
    std::uint64_t take_wrong_rests() { return std::exchange(wrong_rests_, 0); }

private:
    template <bool Checked>
    bool run(std::size_t base);
    template <bool Checked>
    bool run_body(std::size_t base);
    void tail(Frame& f);
    void walk_generic(state::BehaviorRecord& graph);
    void push(Instance& instance, LinkedBody& linked, state::BehaviorRecord& graph, bool generic);
    void check_top();
    bool leave_here() { return leave_every_ != 0 && ++places_ % leave_every_ == 0; }

    // rest.cpp
    bool ready(const Instance& instance, LinkedBody& linked);
    // The number among Body::delays of a link; None: not one of them.
    static std::uint32_t delay_number(const Instance& instance, const Body& body, program::LinkId link);
    static bool look(const Instance& instance, const LinkedBody& linked, Rest& rest, std::uint32_t but = None);
    void check_rest(const Instance& instance, const LinkedBody& linked, const Rest& rest, std::uint32_t but);
    static void store_rest(const Instance& instance, LinkedBody& linked);
    static void generic_ends(Instance& instance, LinkedBody& linked);
    static void settle(const Instance& instance, LinkedBody& linked);
    static void mark(const Instance& instance, const LinkedBody& linked, bool on);
    void write_out(Frame& f, std::size_t late_end);

    interp::Interpreter& interp_;
    std::vector<Frame> frames_;
    // The fired links with a delay of 1 (Body::delays) of the bodies in
    // progress, in the order they fired, a sub-graph's after its parent's.
    std::vector<std::uint32_t> late_;
    // No register is live across a call, so all frames share them.
    std::vector<std::uint8_t> registers_;
    std::int32_t result_ = interp::block_result::Ok;
    std::uint64_t executes_ = 0;
    Generic generic_;
    std::uint64_t leave_every_ = 0;
    std::uint64_t places_ = 0;
    std::uint64_t wrong_rests_ = 0;
    Check check_;
};

}  // namespace reck2::lean
