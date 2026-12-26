// The generic code (docs/spec/lean-code.md section 5): the four scheduler
// functions of CKBehavior::Execute (src/reference/graph_interpreter.cpp has
// them as loops: check_ios_activation, the pop loop, find_next_behaviors,
// check_behavior_activity) transcribed for one graph, every loop over a
// program list unrolled, every program field replaced by its value, every
// state read or write one instruction, in the same order.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "reck2/lean/block_table.hpp"
#include "reck2/lean/code.hpp"
#include "reck2/program/flags.hpp"

namespace reck2::lean {

namespace bf = program::behavior_flags;
namespace lf = program::link_old_flags;

namespace {

class Compiler {
public:
    explicit Compiler(const Source& s) : s_(s) {}

    Code run() {
        emit(Op::Stop);  // StopPosition
        procedure_of(0);
        for (std::size_t i = 0; i < graphs_.size(); ++i)
            procedure(graphs_[i]);
        return std::move(out_);
    }

private:
    std::uint32_t here() const { return static_cast<std::uint32_t>(out_.code.size()); }
    std::uint32_t emit(Op op, std::uint32_t a = 0, std::uint32_t b = 0, std::uint32_t r = 0) {
        out_.code.push_back({op, r, a, b});
        return here() - 1;
    }
    void mark(Op op, std::uint32_t link) {
        if (!s_.options.owned)
            emit(op, link, lf::TriggeredThisFrame);
    }
    // A forward branch on register r; patch() makes it land here.
    std::uint32_t branch(Op op, std::uint32_t r) { return emit(op, 0, 0, r); }
    void patch(std::uint32_t pos) { out_.code[pos].a = here(); }

    // The procedure number of a graph, which is compiled after those before it.
    std::uint32_t procedure_of(std::uint32_t graph) {
        const auto it = std::find(graphs_.begin(), graphs_.end(), graph);
        if (it != graphs_.end())
            return static_cast<std::uint32_t>(it - graphs_.begin());
        graphs_.push_back(graph);
        return static_cast<std::uint32_t>(graphs_.size() - 1);
    }

    void procedure(std::uint32_t graph);
    void call(std::uint32_t sub);
    void after_call(std::uint32_t graph, std::uint32_t sub);

    const Source& s_;
    Code out_;
    std::vector<std::uint32_t> graphs_;
};

// Register 0 is the scratch register; the scan gives each firing link its
// own, because the sources and the targets are switched in two later rounds.
void Compiler::procedure(std::uint32_t graph) {
    const Source::Behavior& g = s_.behaviors[graph];
    Procedure p;
    p.graph = graph;
    p.scan = here();
    std::uint32_t registers = 1;

    // CheckIOsActivation (ck-scheduling.md 2.2): the graph's links in order.
    struct Fired {
        std::uint32_t r;
        const Source::Link& link;
    };
    std::vector<Fired> fired;
    for (const std::uint32_t l : g.links) {
        const Source::Link& link = s_.links[l];
        mark(Op::LinkClear, l);
        if (link.start == None)
            continue;  // reads as inactive
        const std::uint32_t r = registers++;
        emit(Op::IoGet, link.start, 0, r);
        const std::uint32_t skip = branch(Op::BranchFalse, r);
        mark(Op::LinkSet, l);
        if (link.delay != 0)
            emit(Op::Queue, l);
        patch(skip);
        fired.push_back({r, link});
    }
    // All sources off, then all targets on; an IN target's owner goes
    // ACTIVE, the graph itself too.
    for (const Fired& f : fired) {
        const std::uint32_t skip = branch(Op::BranchFalse, f.r);
        emit(Op::IoClear, f.link.start);
        patch(skip);
    }
    for (const Fired& f : fired) {
        if (f.link.delay != 0 || f.link.end == None)
            continue;
        const Source::Io& target = s_.ios[f.link.end];
        const std::uint32_t skip = branch(Op::BranchFalse, f.r);
        emit(Op::IoSet, f.link.end);
        if (target.input && target.owner != None)
            emit(Op::FlagSet, target.owner, bf::Active);
        patch(skip);
    }
    // The first stack: active children pushed from the last to the first,
    // so children[0] is on top; the graph itself is skipped.
    emit(Op::StackClear);
    for (std::size_t k = g.children.size(); k-- > 0;) {
        const std::uint32_t sub = g.children[k];
        if (sub == graph)
            continue;
        emit(Op::FlagTest, sub, bf::Active);
        const std::uint32_t skip = branch(Op::BranchFalse, 0);
        emit(Op::FlagSet, sub, bf::Reserved0);
        emit(Op::Push, sub);
        patch(skip);
    }

    // The loop (2.1): pop, clear RESERVED0, execute, then
    // FindNextBehaviorsToExecute.
    p.loop = emit(Op::Pop);
    for (const std::uint32_t sub : g.subs) {
        const std::uint32_t pos = here();
        emit(Op::FlagClear, sub, bf::Reserved0);
        call(sub);
        p.subs.push_back({sub, pos, here()});
        after_call(graph, sub);
        emit(Op::Branch, p.loop);
    }

    // CheckBehaviorActivity (2.5): ACTIVE cleared, set again when the delayed
    // list is not empty or a child is ACTIVE or waits for a message.
    p.tail = here();
    out_.code[p.loop].a = p.tail;
    emit(Op::Delayed);
    emit(Op::FlagClear, graph, bf::Active);
    std::vector<std::uint32_t> keep;
    emit(Op::DelayedAny);
    keep.push_back(branch(Op::BranchTrue, 0));
    for (const std::uint32_t sub : g.children) {
        emit(Op::FlagTest, sub, bf::Active | bf::WaitsForMessage);
        keep.push_back(branch(Op::BranchTrue, 0));
    }
    emit(Op::Ret);
    for (const std::uint32_t pos : keep)
        patch(pos);
    emit(Op::FlagSet, graph, bf::Active);
    emit(Op::Ret);

    out_.registers = std::max(out_.registers, registers);
    out_.procedures.push_back(std::move(p));
}

void Compiler::call(std::uint32_t sub) {
    if (s_.behaviors[sub].graph) {
        emit(Op::CallGraph, sub, procedure_of(sub));
        return;
    }
    emit(Op::CallBlock, sub);
    if (std::find(out_.blocks.begin(), out_.blocks.end(), sub) == out_.blocks.end())
        out_.blocks.push_back(sub);
}

// FindNextBehaviorsToExecute (2.3) for `sub`, in `graph`: its outputs in
// order, each active one cleared, then the links of the output's OWN list
// in order; an IN target of another behaviour goes ACTIVE and, unless
// queued, into the stack by priority.
void Compiler::after_call(std::uint32_t graph, std::uint32_t sub) {
    for (const std::uint32_t out : s_.behaviors[sub].outputs) {
        emit(Op::IoGet, out);
        const std::uint32_t skip = branch(Op::BranchFalse, 0);
        emit(Op::IoClear, out);
        for (const std::uint32_t l : s_.ios[out].links) {
            const Source::Link& link = s_.links[l];
            mark(Op::LinkSet, l);
            if (link.delay != 0) {
                emit(Op::Queue, l);
                continue;
            }
            if (link.end == None)
                continue;
            emit(Op::IoSet, link.end);
            const Source::Io& target = s_.ios[link.end];
            const std::uint32_t next = target.owner;
            if (!target.input || next == None || next == graph)
                continue;
            emit(Op::FlagSet, next, bf::Active);
            emit(Op::FlagTest, next, bf::Reserved0);
            const std::uint32_t queued = branch(Op::BranchTrue, 0);
            emit(Op::FlagSet, next, bf::Reserved0);
            emit(Op::Insert, next, static_cast<std::uint32_t>(s_.behaviors[next].priority));
            patch(queued);
        }
        patch(skip);
    }
}

Resting resting(const Source& source, const Body& body) {
    Resting waits;
    for (std::size_t n = 0; n < body.children.size(); ++n) {
        const std::uint64_t bit = std::uint64_t{1} << n;
        const Source::Behavior& b = source.behaviors[body.children[n].behavior];
        const Source::Function& f = b.function;
        const BlockRow* const row = b.graph || f.host != 0 ? nullptr : block_row(f.prototype, f.version);
        if (b.graph)
            waits.graphs |= bit;
        else if (!row || !holds_for(*row, f.name.empty() ? nullptr : f.name.c_str()))
            continue;
        else if (row->wait == Wait::Message)
            waits.message |= bit;
        else if (row->wait == Wait::Countdown && row->counter >= 0)
            waits.countdown |= bit;
    }
    return waits;
}

}  // namespace

Code compile(const Source& source) {
    Code code = Compiler(source).run();
    std::vector<std::uint32_t> graphs;
    for (const Procedure& p : code.procedures)
        graphs.push_back(p.graph);
    if (!source.options.generic_only)
        code.bodies = make_bodies(source, graphs);
    for (const Body& body : code.bodies)
        code.resting.push_back(resting(source, body));
    if (source.options.owned)
        code.layout = make_layout(source, graphs);
    return code;
}

}  // namespace reck2::lean
