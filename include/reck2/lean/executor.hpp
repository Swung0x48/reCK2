#pragma once

// Instances and the executor (docs/spec/lean-code.md section 7).
//
// An Instance is compiled code linked to one graph of a host: what stands
// behind every number the code uses, and how to call each of its blocks. One
// that native code runs has no other code until that is needed: need_code()
// makes it, when the native code is left or cannot start.
//
// The executor runs linked code. It goes where a frame says to go on, to the
// end, and nothing else: it compiles nothing, asks no assumption whether it
// still holds, and reads no program entry. Where the code has nothing for a
// place it stops, and the driver (driver.hpp) goes on from there.
//
// A graph runs its body (body.hpp; body_run.hpp) from its Rest, which the end
// of its last Execute stored, whichever code ran. A graph's Rest is one of:
// Body, the body starts from what the Rest says; Generic, the generic code
// runs, because something is left over that no body starts from, or there is no
// body; Look, read it from the host at the next Execute (rest.hpp), which is
// for a graph that never ran and for one that somebody else has written since.
// An Execute inside another one stores nothing.
//
// What a body owes the host's state:
// - between Executes, TRIGGEREDTHISFRAME of the links that fired in the last
//   one: `fired`, by arc.
// - inside one, that, the stack with its RESERVED0 bits, and the fired links
//   with a delay of 1 (the delayed list, IN_DELAYED_LIST, the countdown), but
//   for those before a longer one. Written out, the frame goes on in the
//   generic code at the same place.
// It is written out when somebody looks or writes (driver.hpp).
//
// Native code (native.hpp) has the same in the script's block at every call:
// the stack and the fired links with a delay of 1 in the Queue of each graph
// it has begun, which children are on in the graphs' own records, and which
// block runs in the Header. Written out, all these graphs go on in the generic
// code: the native code comes back to its host from the inside out
// (native::Host::left), each graph once its child is over.
//
// It asks the Host (reader.hpp) for the instructions of section 4:
//
//   flags(b)  add_flags(b, bits)  drop_flags(b, bits)
//   active(io)  set_active(io, on)  mark(link, bits)  unmark(link, bits)
//   queue_link(graph, link)  walk_delayed(graph)  any_delayed(graph)
//   scanned(graph): its links were scanned, for a host that counts them
//   clear_stack(graph): empty, with room for every child
//   empty(graph)  pop(graph)
//   top(graph) for an owning host, on_top(graph, b) for a host over CK's objects
//   push(graph, b)  insert(graph, b, priority)
//   Block, block(b), call(Block, graph): Execute of a block out of `graph`
//   run_kernel(Block, KernelResult&): runs the kernel of a block the block
//       table lets a body call by it, with all an Execute of it leaves but the
//       opened outputs, which are in the result; false: it has none now, nothing
//       was done, and it is to be called
//   dropped(graph): a graph Execute that began inside a call broke off
//   enter(graph)  leave(graph, parent, timing): what else an Execute of a
//       sub-graph begins and ends with; false: it is not to run
//   Timing, timing(): what the host notes when a graph Execute begins
//   limit()  loop_limit_hit(graph)
//   Id, id(b), find(Id): a name that outlives the behavior; null when gone
//
// and for bodies:
//
//   marks(link)  countdown(link)
//   pass_delayed(link): a link with a delay of 1 fired and is due in this very
//       Execute, the end of the link is the body's; false: it is not due, its
//       countdown says so, and it is to be queued
//   each_delayed(graph, f): f(Link*) for the delayed list in its order; null:
//       one that is gone
//   any_input(graph), of a host that owns the state: whether an own input is
//       on; one that starts no link may count, the scan passes it over
//   masks(graph), of such a host: which children are on and which wait for a
//       message (own/record.hpp), bit n the body's child n. It is their one
//       home: a body works on it, and in a register from call to call
//   set_on(graph, on), of such a host: ACTIVE of the graph

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

#include "reck2/lean/cache.hpp"
#include "reck2/lean/kernel_call.hpp"
#include "reck2/lean/native_steps.hpp"
#include "reck2/lean/reader.hpp"
#include "reck2/own/record.hpp"
#include "reck2/program/flags.hpp"

namespace reck2::lean {

// What an Execute gives (CK_BEHAVIOR_RETURN).
inline constexpr std::int32_t ResultOk = 0;
inline constexpr std::int32_t ResultInfiniteLoop = 8;

// Whether the host has marks for the links that fired. One that owns the state
// has none, and nothing here keeps account of them.
template <typename Host>
inline constexpr bool KeepsMarks = !OwnsState<Host>;

// Where a graph stands between two Executes, beside the masks of its children. Of a host that owns the state, `input` is
// read from the ports at every start of a body: whoever opens an input of a graph writes its word and tells nobody.
struct Rest {
    enum class Start : std::uint8_t { Look, Body, Generic };
    // TRIGGEREDTHISFRAME of the graph's links: those of `fired`, which the
    // host has not yet; the same, and it has them; any, made by others than
    // the body.
    enum class Marks : std::uint8_t { Owed, Written, Any };

    Start start = Start::Look;
    Marks marks = Marks::Any;
    bool input = false;         // an own input is on that starts a link
};

constexpr std::uint64_t child_bit(std::size_t n) {
    return std::uint64_t{1} << n;
}

// Pop targets and source adjacency for the indexed entry shared by generic code and bodies.
// A child's outputs are consumed on return. Only external writes can leave any for the next entry.
struct GenericIndex {
    struct Target {
        const Procedure::Sub* sub = nullptr;
        struct Segment { std::uint32_t body, generic; };
        std::vector<Segment> segments;  // by output, with one past the last for the empty set
        bool pending = false;
    };
    std::unordered_map<const void*, Target> targets;
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> inputs;  // by port position
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> outputs;  // by IO
    std::vector<Target*> changed;  // the targets live as long as this table
    std::vector<std::uint32_t> fired;
    bool can_scan = false;
    bool all_outputs = true;  // a restore or a write with no known owner

    void note(Target& target) {
        if (!std::exchange(target.pending, true))
            changed.push_back(&target);
    }

    void inspect_all() {
        if (std::exchange(all_outputs, false))
            for (auto& [_, target] : targets)
                note(target);
    }

    void touched(const void* record) {
        if (!can_scan || all_outputs)
            return;
        const auto it = targets.find(record);
        if (it == targets.end())
            all_outputs = true;
        else
            note(it->second);
    }
};

// A body can be on the stack only once. A nested Execute uses the host stack.
// Each graph therefore owns its own scratch, also while a child graph runs.
struct WideQueue {
    explicit WideQueue(const Body& b, bool marks)
        : first(b.children.size()), queued(b.children.size()), late(marks ? b.delays.size() : 0),
          active(marks ? b.children.size() : 0), waiting(marks ? b.children.size() : 0) {
        stack.reserve(b.children.size());
    }

    own::SparseSet first, queued, late;
    std::vector<std::uint32_t> stack;
    std::int64_t calls = 0;  // native pops, including the current child, even at a limit of INT32_MAX
    // Only for hosts whose flags are separate from the masks.
    own::SparseSet active, waiting;
    std::unordered_map<const void*, std::uint32_t> delays;

    void begin(bool flat) {
        if (flat)
            return;
        first.each([&](std::uint32_t n) {
            stack.push_back(n);
            queued.set(n, true);
            first.set(n, false);
        }, true);
    }

    template <class Children>
    void want(std::uint32_t child, const Children& children, bool flat) {
        if (first.has(child) || queued.has(child))
            return;
        auto at = stack.end();
        if (!flat)
            while (at != stack.begin() && children[child].priority < children[*(at - 1)].priority)
                --at;
        stack.insert(at, child);
        queued.set(child, true);
    }

    std::uint32_t pop() {
        if (stack.empty()) {
            const auto n = first.first();
            first.set(n, false);
            return n;
        }
        const auto n = stack.back();
        stack.pop_back();
        queued.set(n, false);
        return n;
    }
};

// A body with the addresses of its records in place of their numbers. What every
// Execute of it asks is here itself, and does not lead to the compiled code.
template <typename Host>
struct LinkedBody {
    struct Instr {
        BodyOp op = BodyOp::Next;
        std::uint32_t bit = 0;
        std::uint32_t arc = 0;
        std::uint32_t skip = 0;  // test, out, opened; late: the delay's number
        void* at = nullptr;      // the Io or Link of `a`, the LinkedBody of child `bit`
    };
    struct Child {
        typename Host::Behavior* record = nullptr;
        typename Host::Block block{};  // of a block
        LinkedBody* graph = nullptr;   // of a graph
        std::int32_t priority = 0;
        std::uint32_t segment = 0;
        bool kernel = false;
    };

    Rest rest;
    own::ChildMasks masks;  // for a host that does not own the state, whose behaviors have the same in their flags
    std::vector<Instr> code;
    std::vector<Child> children;
    std::vector<std::uint64_t> fired;  // a bit per arc
    // The links that were in the delayed list at the last tail, by number of
    // Body::delays: the walk marks them, the next start takes it back.
    std::vector<std::uint32_t> walked;
    std::uint32_t scan = 0, begin = 0;  // as in Body
    bool flat = false;
    const Body* body = nullptr;
    const Procedure* procedure = nullptr;
    std::unique_ptr<GenericIndex> index;
    std::unique_ptr<WideQueue> wide;
    std::vector<std::uint32_t> fired_words;
};

// Printed code of an instance (native.hpp), with whatever it runs on. The host makes it for a packed one
// (Driver::prepare) and the driver starts it.
class NativeCode {
public:
    NativeCode(std::shared_ptr<const std::byte[]> block, std::size_t scratch_bytes)
        : memory(std::move(block)), scratch_((scratch_bytes + sizeof(std::uint64_t) - 1) / sizeof(std::uint64_t)) {}
    virtual ~NativeCode() = default;
    // An Execute of the script from where its records say it stands; they say it again afterwards. Whether it stays
    // active. `limit`: native::Frame::limit.
    virtual bool run(std::int32_t limit) = 0;
    // The first time in a run that somebody else writes the script's state, before that write, while the block Header::at
    // runs. Gives what its site has opened so far, which goes into its ports: the write may take it back.
    virtual std::uint64_t interrupted() { return 0; }

    // The script's block. An edit during a run may take every record out of it.
    const std::shared_ptr<const std::byte[]> memory;
    // What it works with during an Execute: native::Header and the Queues, where the script's layout says.
    std::byte* scratch() { return reinterpret_cast<std::byte*>(scratch_.data()); }

private:
    std::vector<std::uint64_t> scratch_;
};

// By what an Execute from outside ran: by native code, or why not.
enum class Way : std::uint8_t {
    Native,
    Nested,     // inside another one
    Shared,     // Instance::shared
    NotPacked,  // made since the last prepare()
    TakenOut,   // Driver::drop_native() since then
    NoCode,     // the host has none
    NotAtRest,  // something is left over that no body starts from
};
inline constexpr std::size_t Ways = 7;

// The Executes of a script that has native code, or had some.
struct Ran {
    std::array<std::uint64_t, Ways> by{};  // by Way
    std::uint64_t looks = 0;               // how often its graphs were looked at first (Executor::native_ready)
    std::uint64_t slept = 0;               // that were left out, as it only waited (own/sleepers.hpp)
    std::uint64_t left = 0;                // of the native ones, those that ended in generic code
};

template <typename Host>
struct Instance {
    std::shared_ptr<const Compiled> compiled;
    Records<Host> records;                     // by the numbers of compiled->source
    std::vector<typename Host::Block> blocks;  // by behavior number; of compiled->outline.blocks
    const Code* code = nullptr;                // of `compiled`; null: only native code has run it so far
    std::vector<LinkedBody<Host>> bodies;      // by procedure; with `code`
    // Another instance keeps Rests of the same records, or another graph has
    // the state of a child: this one always runs the generic code, and each
    // Execute is news to the other instances.
    bool shared = false;
    bool wide = false;
    struct Index {
        struct Location { LinkedBody<Host>* parent = nullptr; LinkedBody<Host>* graph = nullptr; };
        std::unordered_map<const void*, Location> locations;
        own::SparseSet dirty;
    };
    std::unique_ptr<Index> index{};
    // What is left to do for a message about one of its records. Many come at
    // once, about every behavior of a script: only the first one has work.
    enum class Since : std::uint8_t {
        Ran,        // it is running, or ran since the last message
        Written,    // all it owed is written out
        Forgotten,  // and it will look where its graphs stand
    };
    Since since = Since::Ran;

    std::unique_ptr<NativeCode> native{};  // none: the bodies run it
    // Every graph stands where a body, and so native code, can start, and nobody has written since; a message takes it
    // back (Executor::forget).
    bool at_rest = false;
    // Keep the root and its first busy mask together for the phase. The node stays put across packing.
    typename Host::Behavior* root = nullptr;
    std::uint64_t root_busy = 0;  // first word of children that rule out sleep
    Ran* ran = nullptr;  // where its Executes are counted; null: they are not
};

template <typename Host>
void link_body(Instance<Host>& in, std::uint32_t procedure) {
    LinkedBody<Host>& linked = in.bodies[procedure];
    linked.procedure = &in.code->procedures[procedure];
    linked.rest.start = Rest::Start::Generic;
    if (in.code->bodies.empty())
        return;
    const Body& body = in.code->bodies[procedure];
    linked.body = &body;
    if (body.refusal != Refusal::No)
        return;
    linked.rest.start = Rest::Start::Look;
    if (in.wide) {
        linked.wide = std::make_unique<WideQueue>(body, KeepsMarks<Host>);
        for (std::uint32_t i = 0; i < body.delays.size(); ++i)
            linked.wide->delays.emplace(in.records.links[body.delays[i].link], i);
    }
    linked.scan = body.scan;
    linked.begin = body.begin;
    linked.flat = body.flat;
    if constexpr (KeepsMarks<Host>)
        linked.fired.resize((body.arcs.size() + 63) / 64);
    for (const Body::Child& c : body.children)
        linked.children.push_back({in.records.behaviors[c.behavior], in.blocks[c.behavior],
                                   c.procedure == None ? nullptr : &in.bodies[c.procedure], c.priority, c.segment, c.kernel});
    for (const BodyInstr& i : body.code) {
        auto& to = linked.code.emplace_back(typename LinkedBody<Host>::Instr{
            i.op, i.bit, i.arc, i.skip, nullptr});
        switch (i.op) {
        case BodyOp::Test:
        case BodyOp::Out:
        case BodyOp::Opened:
        case BodyOp::Want:
        case BodyOp::Wake:
        case BodyOp::SelfOut:
            to.at = in.records.ios[i.a];
            break;
        case BodyOp::Input:
            to.at = linked.children[i.bit].graph;
            break;
        case BodyOp::Late:
        case BodyOp::Long:
            to.skip = i.a;
            to.at = in.records.links[body.delays[i.a].link];
            break;
        case BodyOp::Begin:
        case BodyOp::Next:
            break;
        }
    }
}

template <typename Host>
void link_code(Instance<Host>& in) {
    in.code = &in.compiled->code();
    in.bodies.resize(in.code->procedures.size());
    in.wide = in.compiled->source.options.wide || std::ranges::any_of(in.code->bodies, [](const Body& b) { return !b.compact(); });
    for (std::uint32_t p = 0; p < in.bodies.size(); ++p)
        link_body(in, p);
}

// Without its interpreted code (link_code).
template <typename Host>
Instance<Host> link(Host& host, std::shared_ptr<const Compiled> compiled, Records<Host> records) {
    Instance<Host> in{std::move(compiled), std::move(records), {}, nullptr, {}};
    in.root = in.records.behaviors.front();
    in.root_busy = in.compiled->outline.graphs.front().first.busy;
    in.blocks.resize(in.records.behaviors.size());
    for (const std::uint32_t b : in.compiled->outline.blocks)
        in.blocks[b] = host.block(*in.records.behaviors[b]);
    return in;
}

// Frame::next while native code runs, which is nowhere in the instance's code.
inline constexpr std::uint32_t NativePosition = StopPosition + 1;

// One graph Execute in progress.
template <typename Host>
struct Frame {
    Frame() {}  // leaves `queue` as it is

    Instance<Host>* instance = nullptr;
    LinkedBody<Host>* linked = nullptr;
    typename Host::Behavior* graph = nullptr;
    // The continuation: where to go on once the call in progress returns; in
    // the body's code while `body`.
    std::uint32_t next = StopPosition;
    typename Host::Id child{};  // the behavior that call runs; none at the loop head
    std::int64_t pops = 0;  // a limit of INT32_MAX still permits one last call
    std::int32_t limit = 0;  // the loop limit when the Execute began (CK reads it once)
    std::int32_t result = ResultOk;
    typename Host::Timing timing{};

    // Of a body, complete whenever something else runs. What the stack holds
    // is `queue`, its top last, above the children of `first`, the lowest on
    // top; `queued` are those in `queue`.
    bool body = false;
    KernelResult* kernel = nullptr;  // partial outputs while a kernel is on the call stack
    // A mark for the time native code runs: `child` is its ordinary call, `next` is StopPosition once its instance is
    // taken out, `result` what the Execute returns. Nothing here is run or goes on.
    bool native = false;
    std::uint32_t child_number = 0;  // of `child`
    std::uint32_t depth = 0;         // of `queue`
    std::size_t late = 0;           // where its fired links with a delay of 1 begin in Executor::late_
    std::uint64_t first = 0;
    std::uint64_t queued = 0;
    std::uint8_t queue[64];
};

// How often the generic code ran a graph, and why.
struct Generic {
    std::uint64_t looks = 0;        // starts that looked, whichever way they went on
    std::uint64_t not_ready = 0;    // something was left over that no body starts from
    std::uint64_t refused = 0;      // no body
    std::uint64_t called = 0;       // called by generic code, shared or nested
    std::uint64_t written_out = 0;  // bodies that went on in the generic code
    // Scheduler work, counted only by the checking executor.
    std::uint64_t sources = 0;     // link source tests on entry
    std::uint64_t children = 0;    // individual children tested for the initial stack
    std::uint64_t probes = 0;      // candidates examined by Pop
    std::uint64_t words = 0;       // active words tested for the initial stack
    std::uint64_t delays = 0;      // countdowns visited by indexed tails
    std::uint64_t bulk = 0;        // full output inspections on binding or unknown writes

    std::uint64_t executes() const { return not_ready + refused + called + written_out; }
    Generic& operator+=(const Generic& o) {
        looks += o.looks;
        not_ready += o.not_ready;
        refused += o.refused;
        called += o.called;
        written_out += o.written_out;
        sources += o.sources;
        children += o.children;
        probes += o.probes;
        words += o.words;
        delays += o.delays;
        bulk += o.bulk;
        return *this;
    }
    friend Generic operator-(const Generic& a, const Generic& b) {
        return {a.looks - b.looks, a.not_ready - b.not_ready, a.refused - b.refused, a.called - b.called,
                a.written_out - b.written_out, a.sources - b.sources, a.children - b.children, a.probes - b.probes,
                a.words - b.words, a.delays - b.delays, a.bulk - b.bulk};
    }
};

// The interpreted code of the instances.
struct Interpreted {
    std::uint64_t instances = 0;  // that were given some
    std::int64_t compile_ns = 0;  // finding or making it
    std::int64_t link_ns = 0;
};

// The calls of blocks.
struct Calls {
    std::uint64_t kernels = 0;   // by the kernel, out of a body
    std::uint64_t ordinary = 0;  // Executes
    std::uint64_t without = 0;   // of these, those a body would have called by a kernel, but the block had none just then
};

template <typename Host>
class Executor {
public:
    using Behavior = typename Host::Behavior;
    using Io = typename Host::Io;
    using Link = typename Host::Link;
    // Looks at an instance before and after each call (the check mode; driver.hpp).
    using Check = std::function<void(const Instance<Host>&)>;

    explicit Executor(Host& host) : host_(host) {}

    // The graph Executes in progress, a sub-graph's above its parent's.
    std::vector<Frame<Host>>& frames() { return frames_; }
    const std::vector<Frame<Host>>& frames() const { return frames_; }

    // Gives an instance its interpreted code, if it has none yet. Everything but native code asks here first; also in the
    // middle of a run of that, when somebody writes the script's state or edits it: it is the code of the graph as it was.
    void need_code(Instance<Host>& instance);
    const Interpreted& interpreted() const { return interpreted_; }

    // Starts an Execute of `graph`, the instance's own graph. `generic`: runs
    // no body.
    void start(Instance<Host>& instance, Behavior& graph, bool generic) {
        instance.since = Instance<Host>::Since::Ran;
        instance.at_rest = false;
        push(instance, instance.bodies[0], graph, generic);
    }

    // Whether native code can start: known since its last run, or looked at anew after a message.
    bool native_ready(Instance<Host>& instance) {
        if (!instance.at_rest) {
            instance.at_rest = all_at_rest(instance);
            if (instance.ran)
                ++instance.ran->looks;
        }
        return instance.at_rest;
    }
    // The state is again one the instance was at rest in. Only native code goes by that alone: a body still looks for
    // itself.
    void put_to_rest(Instance<Host>& instance) {
        if (!instance.native || instance.shared)
            return;
        instance.since = Instance<Host>::Since::Ran;  // the next message takes at_rest back
        instance.at_rest = true;
    }
    // False: it was left on the way.
    bool run_native(Instance<Host>& instance, Behavior& graph);
    // Of the native code of the top frame: Executes of a block of its script, by its number.
    void native_call(std::uint32_t behavior);
    bool native_kernel(std::uint32_t behavior, KernelResult& result);
    // Leaves that native code where it is: `graph` is the innermost one it has begun, by its procedure.
    void leave_native(std::uint32_t graph);
    // ... the one whose block runs.
    void leave_native() { forget(*frames_.back().instance); }
    // The frame in which run() ends the Execute of a graph that was left; its child `child` is over (native::Host::left),
    // or None: at the loop head.
    void resume_native(std::uint32_t graph, std::uint32_t child, std::uint64_t opened, bool again);
    // A fault ended the native code: whatever it had begun above it is gone.
    void drop_native_calls() {
        drop_frames(1, frames_.front().late);
        frames_.front().child = {};
    }
    native::Header& native_header() { return header(*frames_.front().instance); }

    // Runs the top frame, and those below it down to number `base`, to their
    // end; gives true, and result() is what frame `base` returned. False: it
    // stopped in the top frame, which stands after the return of
    // Frame::child, or at its loop head when there is none.
    bool run(std::size_t base) { return check_ ? run<true>(base) : run<false>(base); }
    std::int32_t result() const { return result_; }

    std::uint64_t executes() const { return executes_; }  // Executes begun
    std::uint64_t natives() const { return natives_; }    // ... of them by native code
    const Generic& generic() const { return generic_; }
    const Calls& calls() const { return calls_; }

    // Writes what an instance owes; its bodies in progress go on in the generic
    // code.
    void write_out(Instance<Host>& instance);
    // The same, and nothing is known of where its graphs stand.
    void forget(Instance<Host>& instance, const void* touched = nullptr);

    void set_check(Check check) { check_ = std::move(check); }
    // For tests, in the check mode: every n-th place a body can be left at is
    // one it is left at; 0: none.
    void set_leave_every(std::uint64_t n) { leave_every_ = n; }
    // Of the check mode, since asked last: how often a look at the host
    // contradicted a Rest, or a body in progress after a call.
    std::uint64_t take_wrong_rests() { return std::exchange(wrong_rests_, 0); }

private:
    using Linked = LinkedBody<Host>;

    template <bool Checked>
    const Procedure::Sub* next_sub(Instance<Host>& in, Linked& linked, Behavior& graph) {
        const Records<Host>& at = in.records;
        if constexpr (OwnsState<Host>) {
            if constexpr (Checked)
                ++generic_.probes;
            const auto* top = host_.top(graph);
            if (!top)
                return nullptr;
            if (!linked.index) {
                // A body has one Sub per child in mask order. On a leave we can usually use that
                // position directly. Check identity before trusting it, including for shared children.
                const auto n = host_.child_number(*top);
                const auto& subs = linked.procedure->subs;
                if (n < subs.size() && at.behaviors[subs[n].behavior] == top)
                    return &subs[n];
                host_.index(in, linked);
            }
            const auto& targets = linked.index->targets;
            const auto it = targets.find(top);
            return it == targets.end() ? nullptr : it->second.sub;
        } else {
            for (const Procedure::Sub& s : linked.procedure->subs) {
                if constexpr (Checked)
                    ++generic_.probes;
                if (host_.on_top(graph, *at.behaviors[s.behavior]))
                    return &s;
            }
            return nullptr;
        }
    }

    template <bool Checked>
    bool run(std::size_t base);
    void push(Instance<Host>& instance, Linked& linked, Behavior& graph, bool generic);
    void call(const typename Host::Block& block, Behavior& graph);
    bool run_kernel(const typename Host::Block& block, KernelResult& result);
    void drop_frames(std::size_t depth, std::size_t late);
    void check_top();
    static native::Header& header(const Instance<Host>& in) {
        return *reinterpret_cast<native::Header*>(in.native->scratch() + native::HeaderAt);
    }
    static const native::Queue& queue(const Instance<Host>& in, std::uint32_t graph) {
        return *reinterpret_cast<const native::Queue*>(in.native->scratch() + in.compiled->outline.layout.queues[graph]);
    }

    // body_run.hpp
    template <bool Checked, bool Wide>
    bool run_body(std::size_t base);
    void switch_on(const Linked& linked, std::uint64_t& active, std::uint32_t child, Io& io);
    void tail(Frame<Host>& f);
    // A graph's Execute is over.
    void leave_on(Behavior& graph, bool on) {
        if constexpr (OwnsState<Host>)
            host_.set_on(graph, on);
        else if (on != ((host_.flags(graph) & program::behavior_flags::Active) != 0))
            on ? host_.add_flags(graph, program::behavior_flags::Active) : host_.drop_flags(graph, program::behavior_flags::Active);
    }
    // Of the children of a body's graph.
    static auto& masks(Linked& linked, Behavior& graph) {
        if constexpr (OwnsState<Host>)
            return Host::masks(std::as_const(graph));
        else
            return linked.masks;
    }
    static void put_mask(std::uint64_t& mask, std::uint64_t now) { mask = now; }
    // Nearly always it is what it was, and then the block stays unwritten.
    static void put_mask(const std::uint64_t& mask, std::uint64_t now) {
        if (mask != now)
            state::write(&mask, now);
    }
    // The outputs of a child that is called by its kernel, between their ports
    // and a KernelResult.
    std::uint64_t collect(const Linked& linked, const typename Linked::Child& child);
    void leave_open(const Linked& linked, const typename Linked::Child& child, std::uint64_t opened);
    bool leave_here() { return leave_every_ != 0 && ++places_ % leave_every_ == 0; }

    // rest.hpp
    bool input_on(const Instance<Host>& instance, const Body& body) const;
    bool ready(const Instance<Host>& instance, Linked& linked, Behavior& behavior);
    // The number among Body::delays of a link; None: not one of them.
    static std::uint32_t delay_number(const Instance<Host>& instance, const Body& body, const Link* link);
    static bool queued_by_body(const Instance<Host>& instance, std::uint32_t graph, const Link* link);
    bool nothing_left(const Instance<Host>& instance, std::uint32_t graph, own::ChildMasks& masks, std::uint32_t but,
                      const WideQueue* wide = nullptr) const;
    bool look(const Instance<Host>& instance, const Linked& linked, Rest& rest, own::ChildMasks& masks, std::uint32_t but = None);
    void check_rest(const Instance<Host>& instance, const Linked& linked, const Rest& rest, const own::ChildMasks& masks,
                    std::uint32_t but);
    void store_rest(const Instance<Host>& instance, Linked& linked);
    bool all_at_rest(Instance<Host>& instance);
    void generic_ends(Instance<Host>& instance, Linked& linked);
    void settle(const Instance<Host>& instance, Linked& linked);
    void mark(const Instance<Host>& instance, const Linked& linked, bool on);
    void write_out(Frame<Host>& f, std::size_t late_end);
    void write_out_native(const Instance<Host>& instance, std::uint32_t graph);
    // Switches these outputs of a child on.
    void open_outputs(const Instance<Host>& instance, ChildAt at, std::uint64_t opened);
    // The stack of a graph in progress, as Frame says it.
    void put_stack(const Linked& linked, Behavior& graph, std::uint64_t first, const std::uint8_t* queue, std::size_t depth);
    void put_stack(const Linked& linked, Behavior& graph, const WideQueue& queue);

    Host& host_;
    std::vector<Frame<Host>> frames_;
    std::vector<typename Host::Id> native_children_;  // of native code that is left, by procedure: the child it had begun
    // The fired links with a delay of 1 (Body::delays) of the bodies in
    // progress, in the order they fired, a sub-graph's after its parent's.
    std::vector<std::uint32_t> late_;
    // No register is live across a call, so all frames share them.
    std::vector<std::uint8_t> registers_;
    std::int32_t result_ = ResultOk;
    std::uint64_t executes_ = 0;
    std::uint64_t natives_ = 0;
    Generic generic_;
    Calls calls_;
    Interpreted interpreted_;
    std::uint64_t leave_every_ = 0;
    std::uint64_t places_ = 0;
    std::uint64_t wrong_rests_ = 0;
    Check check_;
};

template <typename Host>
void Executor<Host>::need_code(Instance<Host>& in) {
    using Clock = std::chrono::steady_clock;
    if (in.code)
        return;
    const Clock::time_point start = Clock::now();
    in.compiled->code();
    const Clock::time_point compiled = Clock::now();
    link_code(in);
    if constexpr (OwnsState<Host>) {
        if (in.wide) {
            in.index = std::make_unique<typename Instance<Host>::Index>();
            in.index->dirty = own::SparseSet(in.bodies.size());
            for (auto* b : in.records.behaviors)
                if (b->index)
                    b->rebuild_index();  // a previous compact binding may have written ports directly
        }
        for (Linked& b : in.bodies) {
            if (b.code.empty() || in.wide)
                host_.index(in, b);
            if (in.index) {
                in.index->locations[in.records.behaviors[b.procedure->graph]].graph = &b;
                for (const auto& c : b.children)
                    in.index->locations[c.record].parent = &b;
                in.index->dirty.set(static_cast<std::uint32_t>(&b - in.bodies.data()), true);
            }
        }
    }
    const Clock::time_point end = Clock::now();
    ++interpreted_.instances;
    interpreted_.compile_ns += std::chrono::nanoseconds(compiled - start).count();
    interpreted_.link_ns += std::chrono::nanoseconds(end - compiled).count();
    host_.made(end - start);
}

template <typename Host>
void Executor<Host>::push(Instance<Host>& instance, Linked& linked, Behavior& graph, bool generic) {
    ++executes_;
    Frame<Host>& f = frames_.emplace_back();
    f.instance = &instance;
    f.linked = &linked;
    f.graph = &graph;
    f.limit = host_.limit();
    f.timing = host_.timing();
    f.late = late_.size();
    const Rest& rest = linked.rest;
    if (linked.code.empty())
        ++generic_.refused;
    else if (generic)
        ++generic_.called;
    else if (ready(instance, linked, graph)) {
        host_.scanned(graph);
        f.body = true;
        if constexpr (OwnsState<Host>) {
            if (linked.wide && linked.index->can_scan) {
                host_.scan(instance, linked, graph, check_ ? &generic_ : nullptr, true);
                f.next = linked.begin;
                return;
            }
        }
        f.next = rest.input ? linked.scan : linked.begin;
        return;
    }
    f.next = linked.procedure->scan;
    linked.rest.marks = Rest::Marks::Any;  // the scan takes back those there are
}

template <typename Host>
void Executor<Host>::call(const typename Host::Block& block, Behavior& graph) {
    ++calls_.ordinary;
    const std::size_t depth = frames_.size();
    const std::size_t late = late_.size();
    host_.call(block, graph);
    drop_frames(depth, late);
}

template <typename Host>
bool Executor<Host>::run_kernel(const typename Host::Block& block, KernelResult& result) {
    const std::size_t depth = frames_.size();
    const std::size_t late = late_.size();
    if (!host_.run_kernel(block, result)) {
        ++calls_.without;
        return false;
    }
    ++calls_.kernels;
    drop_frames(depth, late);
    return true;
}

template <typename Host>
bool Executor<Host>::run_native(Instance<Host>& instance, Behavior& graph) {
    ++executes_;
    ++natives_;
    instance.since = Instance<Host>::Since::Ran;
    Frame<Host>& f = frames_.emplace_back();
    f.instance = &instance;
    f.graph = &graph;
    f.native = true;
    f.next = NativePosition;
    f.late = late_.size();
    f.limit = host_.limit();
    const bool active = instance.native->run(f.limit);
    result_ = frames_.back().result;
    frames_.pop_back();
    leave_on(graph, active);
    native::Header& h = header(instance);
    if (h.changed == 0) [[likely]]
        return true;
    h.changed = 0;
    // Whoever only read its state has not said so (write_out), and what ended its graphs was generic code.
    instance.at_rest = false;
    for (Linked& b : instance.bodies) {
        if (b.rest.start == Rest::Start::Body)
            b.rest.start = Rest::Start::Look;
        if (instance.index) {
            b.index->all_outputs = true;
            instance.index->dirty.set(static_cast<std::uint32_t>(&b - instance.bodies.data()), true);
        }
    }
    if (instance.ran)
        ++instance.ran->left;
    return false;
}

template <typename Host>
void Executor<Host>::native_call(std::uint32_t behavior) {
    Frame<Host>& f = frames_.back();
    f.child = host_.id(*f.instance->records.behaviors[behavior]);
    call(f.instance->blocks[behavior], *f.graph);
    frames_.back().child = {};  // the call may have moved the frame
}

template <typename Host>
bool Executor<Host>::native_kernel(std::uint32_t behavior, KernelResult& result) {
    return run_kernel(frames_.back().instance->blocks[behavior], result);
}

// After a call: an Execute inside the block that broke off left its frames, as
// CK2 catches an access violation in the block around it.
template <typename Host>
void Executor<Host>::drop_frames(std::size_t depth, std::size_t late) {
    for (; frames_.size() > depth; frames_.pop_back())
        host_.dropped(*frames_.back().graph);
    late_.resize(late);
}

// In the check mode, unless the frame already goes on in the driver.
template <typename Host>
void Executor<Host>::check_top() {
    if (frames_.back().body || frames_.back().next != StopPosition)
        check_(*frames_.back().instance);
}

template <typename Host>
template <bool Checked>
bool Executor<Host>::run(std::size_t base) {
    for (;;) {
        // Taken anew after every call and return: the frames may have moved,
        // and the continuation with them.
        if (frames_.back().body) {
            if (frames_.back().instance->wide ? run_body<Checked, true>(base) : run_body<Checked, false>(base))
                return true;
            continue;
        }
        Frame<Host>& f = frames_.back();
        Instance<Host>& in = *f.instance;
        const Instr* const code = in.code->code.data();
        const Records<Host>& at = in.records;
        if (registers_.size() < in.code->registers)
            registers_.resize(in.code->registers);
        std::uint8_t* const reg = registers_.data();
        Behavior& graph = *f.graph;
        std::uint32_t pc = f.next;
        if constexpr (OwnsState<Host>) {
            if (pc == f.linked->procedure->scan && !in.shared && f.linked->index && f.linked->index->can_scan) {
                host_.scan(in, *f.linked, graph, Checked ? &generic_ : nullptr);
                pc = f.linked->procedure->loop;
            }
        }
        for (bool in_frame = true; in_frame;) {
            const Instr& i = code[pc++];
            switch (i.op) {
            case Op::Stop:
                return false;
            case Op::FlagTest:
                if constexpr (Checked)
                    generic_.children += pc <= f.linked->procedure->loop;
                reg[i.r] = (host_.flags(*at.behaviors[i.a]) & i.b) != 0;
                break;
            case Op::FlagSet:
                host_.add_flags(*at.behaviors[i.a], i.b);
                break;
            case Op::FlagClear:
                host_.drop_flags(*at.behaviors[i.a], i.b);
                break;
            case Op::IoGet:
                if constexpr (OwnsState<Host>) {
                    // Only post-call tests use register zero. Skip closed ports on a wide block,
                    // including on the first return after leaving a body.
                    if (i.r == 0 && f.linked->wide && f.linked->index->can_scan) {
                        const auto owner = in.compiled->source.ios[i.a].owner;
                        const auto& b = *at.behaviors[owner];
                        if (b.record->shape.outputs > own::SparseSet::Width) {
                            const auto next = host_.output_segment(*f.linked->index, b).generic;
                            if (next != pc - 1) {
                                pc = next;
                                break;
                            }
                        }
                    }
                }
                if constexpr (Checked)
                    generic_.sources += pc <= f.linked->procedure->loop;
                reg[i.r] = host_.active(*at.ios[i.a]);
                break;
            case Op::IoSet:
                host_.set_active(*at.ios[i.a], true);
                break;
            case Op::IoClear:
                host_.set_active(*at.ios[i.a], false);
                break;
            case Op::LinkSet:
                host_.mark(*at.links[i.a], i.b);
                break;
            case Op::LinkClear:
                host_.unmark(*at.links[i.a], i.b);
                break;
            case Op::Queue:
                host_.queue_link(graph, *at.links[i.a]);
                break;
            case Op::DelayedAny:
                reg[i.r] = host_.any_delayed(graph);
                break;
            case Op::StackClear:
                host_.scanned(graph);
                host_.clear_stack(graph);
                break;
            case Op::Push:
                host_.push(graph, *at.behaviors[i.a]);
                break;
            case Op::Insert:
                host_.insert(graph, *at.behaviors[i.a], static_cast<std::int32_t>(i.b));
                break;
            case Op::Pop: {
                // The limit is tested before the count, so at most limit + 1
                // pops.
                if (host_.empty(graph)) {
                    pc = i.a;
                    break;
                }
                if (f.pops > f.limit) {
                    host_.loop_limit_hit(graph);
                    f.result = ResultInfiniteLoop;
                    pc = i.a;
                    break;
                }
                const Procedure::Sub* const sub = next_sub<Checked>(in, *f.linked, graph);
                if (!sub) {
                    f.child = {};
                    return false;
                }
                ++f.pops;
                host_.pop(graph);
                pc = sub->pos;
                break;
            }
            case Op::Branch:
                pc = i.a;
                break;
            case Op::BranchTrue:
            case Op::BranchFalse:
                if ((reg[i.r] != 0) == (i.op == Op::BranchTrue))
                    pc = i.a;
                break;
            // A call's return value is ignored (2.1).
            case Op::CallBlock:
                f.next = pc;
                f.child = host_.id(*at.behaviors[i.a]);
                if constexpr (Checked)
                    check_top();
                call(in.blocks[i.a], graph);
                if constexpr (Checked)
                    check_top();
                in_frame = false;
                break;
            case Op::CallGraph: {
                Behavior& sub = *at.behaviors[i.a];
                f.next = pc;
                f.child = host_.id(sub);
                if (!host_.enter(sub))
                    break;  // it did nothing
                push(in, in.bodies[i.b], sub, true);
                in_frame = false;
                break;
            }
            case Op::Delayed:
                if constexpr (OwnsState<Host>) {
                    if (!in.shared && f.linked->index && f.linked->index->can_scan) {
                        host_.walk_delayed(graph, Checked ? &generic_ : nullptr);
                        leave_on(graph, host_.any_delayed(graph) || host_.any_child(graph));
                    } else {
                        host_.walk_delayed(graph);
                        break;
                    }
                } else {
                    host_.walk_delayed(graph);
                    break;
                }
                [[fallthrough]];
            case Op::Ret:
                if (base == 0)  // else an Execute around this one may go on in these graphs
                    generic_ends(in, *f.linked);
                result_ = f.result;
                late_.resize(f.late);
                if (frames_.size() > base + 1)
                    host_.leave(graph, *frames_[frames_.size() - 2].graph, f.timing);
                frames_.pop_back();
                if (frames_.size() == base)
                    return true;
                in_frame = false;
                break;
            }
        }
    }
}

}  // namespace reck2::lean

#include "reck2/lean/body_run.hpp"
#include "reck2/lean/rest.hpp"
