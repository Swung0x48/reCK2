// Lowering (docs/spec/lean-code.md section 5): the four scheduler functions
// of tier 0 (src/interp/interpreter.cpp: check_ios_activation, the pop loop
// of execute, find_next_behaviors, check_behavior_activity) transcribed for
// one graph, every loop over a program list unrolled, every program field
// replaced by its value, every state read or write one instruction, in tier
// 0's order. A stale handle in a list produces nothing, as tier 0 passes it
// over.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <utility>
#include <vector>

#include "reck2/lean/signature.hpp"
#include "reck2/lean/unit.hpp"
#include "reck2/program/flags.hpp"
#include "reck2/state/store.hpp"

namespace reck2::lean {

using namespace program;
namespace bf = behavior_flags;
namespace of = object_flags;
namespace lf = state::link_old_flags;

namespace {

// CKBehaviorIO::GetType() == CK_BEHAVIORIO_IN, as tier 0 tests it.
bool is_in(const Io& io) {
    return (io.object_flags & of::IoTypeMask) == of::IoIn;
}

// The refusal table's one rule: every edit of `ref` raises the structure
// version of `root`. An edit raises the root of the behaviour it touches
// (Module::touch): a behaviour's own, an IO's owner's, a link's start
// owner's (edit.cpp: set_priority, set_io_type, set_link_delay through
// owner_behavior). owner_behavior falls back to the end for a link whose
// start is stale, but set_link_start then touches only the new start's owner,
// so such a link fails here.
bool raises_root_version(const Module& m, BehaviorId root, Ref ref) {
    BehaviorId owner;
    switch (m.kind(ref).value_or(Kind::Prototype)) {
    case Kind::Behavior:
        owner = m.as_behavior(ref);
        break;
    case Kind::Io:
        owner = m.io(m.as_io(ref))->owner;
        break;
    case Kind::Link:
        if (const Io* start = m.io(m.link(m.as_link(ref))->start))
            owner = start->owner;
        break;
    default:
        break;
    }
    return m.root_of(owner) == root;
}

bool runs_as_graph(const Behavior& b) {
    return b.kind == BehaviorKind::Graph && (b.flags & bf::UseFunction) == 0;
}

// The live links the graph's scheduler reads: those of the graph's list (the
// scan), of each direct child's outputs' own lists (find_next_behaviors,
// whoever lists the link) and of the graph's delayed list, which can still
// hold a link that an edit has since taken out of the others.
std::vector<LinkId> scheduler_links(const Module& m, const state::Store& store, BehaviorId graph) {
    const Behavior& g = *m.behavior(graph);
    std::vector<LinkId> links;
    const auto take = [&](const std::vector<LinkId>& list) {
        std::copy_if(list.begin(), list.end(), std::back_inserter(links), [&](LinkId l) { return m.link(l); });
    };
    take(g.links);
    for (BehaviorId c : g.children)
        if (const Behavior* child = m.behavior(c))
            for (IoId out : child->outputs)
                if (const Io* o = m.io(out))
                    take(o->links);
    if (const state::BehaviorState* s = store.behavior(graph))
        take(s->delayed);
    return links;
}

// Definition 3 (lean-code.md section 2): every end of every link the graph's
// scheduler reads is an IO of the graph or of a direct child; every child's
// parent is the graph; and no child's own scheduler reads one of those links
// (a child's link from its output to its input is in that output's list too).
// Then the graph's scheduler and the Executes of its children share only the
// children's own flag bits and IOs. A live link with a stale end is not closed.
// The delayed lists are read once, at lowering: from then on, under one
// structure version, a graph queues only links of its other lists.
bool closed(const Module& m, const state::Store& store, BehaviorId graph) {
    const Behavior& g = *m.behavior(graph);
    const std::vector<LinkId> links = scheduler_links(m, store, graph);
    for (BehaviorId c : g.children) {
        const Behavior* child = m.behavior(c);
        if (!child)
            continue;
        if (child->parent != graph)
            return false;
        if (!runs_as_graph(*child))
            continue;
        const std::vector<LinkId> inner = scheduler_links(m, store, c);
        if (std::find_first_of(links.begin(), links.end(), inner.begin(), inner.end()) != links.end())
            return false;
    }
    const auto ours = [&](IoId io) {
        const Io* x = m.io(io);
        return x && (x->owner == graph || std::find(g.children.begin(), g.children.end(), x->owner) != g.children.end());
    };
    return std::all_of(links.begin(), links.end(),
                       [&](LinkId l) { return ours(m.link(l)->start) && ours(m.link(l)->end); });
}

// Definition 2: a call of `b` is local when it is a local block (a signature
// row covers it and the operations it reaches allow it, local_block), or when
// `b` is a local sub-graph: closed, and every behaviour below it a local block
// or a local sub-graph. `outer` holds the graphs being asked about, so a cycle
// of children is not local. Op's operation is read from the store (its two
// GUID locals, written at load); the unit keeps what they said at lowering.
bool local_call(const Module& m, const value::Values& values, BehaviorId b, std::vector<BehaviorId>& outer) {
    const Behavior* beh = m.behavior(b);
    if (!beh)
        return false;
    if (!runs_as_graph(*beh))
        return local_block(m, values, b);
    if (std::find(outer.begin(), outer.end(), b) != outer.end() || !closed(m, values.store(), b))
        return false;
    outer.push_back(b);
    bool local = true;
    for (BehaviorId c : beh->children)
        if (m.behavior(c) && !local_call(m, values, c, outer))
            local = false;
    outer.pop_back();
    return local;
}

template <typename T>
void add_unique(std::vector<T>& list, T x) {
    if (std::find(list.begin(), list.end(), x) == list.end())
        list.push_back(x);
}

class Lowerer {
public:
    Lowerer(const Module& m, const value::Values& values, BehaviorId root) : m_(m), values_(values), root_(root) {
        unit_.root = root;
        unit_.version = m.behavior(root)->structure_version;
    }

    std::variant<Unit, Refusal> run() {
        graphs_.push_back(root_);
        for (std::size_t i = 0; i < graphs_.size() && !refused_; ++i)
            procedure(graphs_[i]);
        if (refused_)
            return Refusal::OutsideVersion;
        return std::move(unit_);
    }

private:
    // Rows, made on first use. A new row whose entry fails the version rule
    // refuses the root.
    std::uint32_t behavior_row(BehaviorId b) {
        const auto [it, added] = behavior_rows_.try_emplace(b.index, count_of(unit_.behaviors));
        if (added) {
            check(b);
            unit_.behaviors.push_back({b, m_.behavior(b)->priority});
        }
        return it->second;
    }
    std::uint32_t io_row(IoId io) {
        const auto [it, added] = io_rows_.try_emplace(io.index, count_of(unit_.ios));
        if (added) {
            check(io);
            unit_.ios.push_back({io});
        }
        return it->second;
    }
    std::uint32_t link_row(LinkId l) {
        const auto [it, added] = link_rows_.try_emplace(l.index, count_of(unit_.links));
        if (added) {
            check(l);
            unit_.links.push_back({l, m_.link(l)->initial_delay});
        }
        return it->second;
    }
    void check(Ref ref) {
        if (!raises_root_version(m_, root_, ref))
            refused_ = true;
    }
    template <typename T>
    static std::uint32_t count_of(const std::vector<T>& v) {
        return static_cast<std::uint32_t>(v.size());
    }

    std::uint32_t here() const { return count_of(unit_.code); }
    std::uint32_t emit(Op op, std::uint32_t a = 0, std::uint32_t b = 0, std::uint32_t r = 0) {
        unit_.code.push_back({op, r, a, b});
        return here() - 1;
    }
    // A forward branch on register r; patch() makes it land here.
    std::uint32_t branch(Op op, std::uint32_t r) { return emit(op, 0, 0, r); }
    void patch(std::uint32_t pos) { unit_.code[pos].a = here(); }

    void procedure(BehaviorId graph);
    void after_call(BehaviorId graph, BehaviorId beh, std::vector<BehaviorId>& subs);

    const Module& m_;
    const value::Values& values_;
    BehaviorId root_;
    Unit unit_;
    std::map<std::uint32_t, std::uint32_t> behavior_rows_;  // entry number -> row
    std::map<std::uint32_t, std::uint32_t> io_rows_;
    std::map<std::uint32_t, std::uint32_t> link_rows_;
    std::vector<BehaviorId> graphs_;  // to lower, in order of discovery
    bool refused_ = false;
};

// Register 0 is the scratch register; the scan gives each firing link its
// own, because the sources and the targets are switched in two later rounds.
void Lowerer::procedure(BehaviorId graph) {
    const Behavior& g = *m_.behavior(graph);
    Procedure p;
    p.graph = behavior_row(graph);
    p.scan = here();
    p.closed = closed(m_, values_.store(), graph);
    std::uint32_t regs = 1;

    // CheckIOsActivation (ck-scheduling.md 2.2): the graph's links in order.
    struct Fired {
        std::uint32_t r;
        const Link* link;
    };
    std::vector<Fired> fired;
    for (LinkId l : g.links) {
        const Link* link = m_.link(l);
        if (!link)
            continue;
        const std::uint32_t lr = link_row(l);
        emit(Op::LinkClear, lr, lf::TriggeredThisFrame);
        if (!m_.io(link->start))
            continue;  // reads as inactive
        const std::uint32_t r = regs++;
        emit(Op::IoGet, io_row(link->start), 0, r);
        const std::uint32_t skip = branch(Op::BranchFalse, r);
        emit(Op::LinkSet, lr, lf::TriggeredThisFrame);
        if (link->initial_delay != 0)
            emit(Op::Queue, lr);
        patch(skip);
        fired.push_back({r, link});
    }
    // All sources off, then all targets on; an IN target's owner goes
    // ACTIVE, the graph itself too.
    for (const Fired& f : fired) {
        const std::uint32_t skip = branch(Op::BranchFalse, f.r);
        emit(Op::IoClear, io_row(f.link->start));
        patch(skip);
    }
    for (const Fired& f : fired) {
        const Io* target = m_.io(f.link->end);
        if (f.link->initial_delay != 0 || !target)
            continue;
        const std::uint32_t skip = branch(Op::BranchFalse, f.r);
        emit(Op::IoSet, io_row(f.link->end));
        if (is_in(*target) && m_.behavior(target->owner))
            emit(Op::FlagSet, behavior_row(target->owner), bf::Active);
        patch(skip);
    }
    // The first stack: active children pushed from the last to the first,
    // so children[0] is on top; the graph itself is skipped.
    emit(Op::StackClear);
    std::vector<BehaviorId> subs;  // what the stack can hold: children first
    for (BehaviorId sub : g.children)
        if (sub != graph && m_.behavior(sub))
            add_unique(subs, sub);
    for (std::size_t k = g.children.size(); k-- > 0;) {
        const BehaviorId sub = g.children[k];
        if (sub == graph || !m_.behavior(sub))
            continue;
        const std::uint32_t row = behavior_row(sub);
        emit(Op::FlagTest, row, bf::Active);
        const std::uint32_t skip = branch(Op::BranchFalse, 0);
        emit(Op::FlagSet, row, bf::Reserved0);
        emit(Op::Push, row);
        patch(skip);
    }

    // The loop (2.1): pop, clear RESERVED0, execute, then
    // FindNextBehaviorsToExecute. after_call adds to `subs` what its links
    // can queue, so the list is walked by index.
    const std::uint32_t loop = emit(Op::Pop);
    for (std::size_t i = 0; i < subs.size(); ++i) {
        const BehaviorId sub = subs[i];
        const std::uint32_t row = behavior_row(sub);
        std::vector<BehaviorId> outer;
        p.subs.push_back({row, here(), local_call(m_, values_, sub, outer)});
        emit(Op::FlagClear, row, bf::Reserved0);
        emit(Op::Call, row);
        after_call(graph, sub, subs);
        emit(Op::Branch, loop);
        if (runs_as_graph(*m_.behavior(sub)))
            add_unique(graphs_, sub);
    }

    // CheckBehaviorActivity (2.5): ACTIVE cleared, set again when the delayed
    // list is not empty or a child is ACTIVE or waits for a message.
    p.tail = here();
    unit_.code[loop].a = p.tail;
    emit(Op::Delayed);
    emit(Op::FlagClear, p.graph, bf::Active);
    std::vector<std::uint32_t> keep;
    emit(Op::DelayedAny);
    keep.push_back(branch(Op::BranchTrue, 0));
    for (BehaviorId sub : g.children) {
        if (!m_.behavior(sub))
            continue;
        emit(Op::FlagTest, behavior_row(sub), bf::Active | bf::WaitsForMessage);
        keep.push_back(branch(Op::BranchTrue, 0));
    }
    emit(Op::Ret);
    for (std::uint32_t pos : keep)
        patch(pos);
    emit(Op::FlagSet, p.graph, bf::Active);
    emit(Op::Ret);

    p.registers = regs;
    unit_.procedures.push_back(std::move(p));
}

// FindNextBehaviorsToExecute (2.3) for `beh`, in `graph`: its outputs in
// order, each active one cleared, then the links of the output's OWN list
// in order; an IN target of another behaviour goes ACTIVE and, unless
// queued, into the stack by priority.
void Lowerer::after_call(BehaviorId graph, BehaviorId beh, std::vector<BehaviorId>& subs) {
    for (IoId out : m_.behavior(beh)->outputs) {
        const Io* o = m_.io(out);
        if (!o)
            continue;
        const std::uint32_t orow = io_row(out);
        emit(Op::IoGet, orow);
        const std::uint32_t skip = branch(Op::BranchFalse, 0);
        emit(Op::IoClear, orow);
        for (LinkId l : o->links) {
            const Link* link = m_.link(l);
            if (!link)
                continue;
            const std::uint32_t lr = link_row(l);
            emit(Op::LinkSet, lr, lf::TriggeredThisFrame);
            if (link->initial_delay != 0) {
                emit(Op::Queue, lr);
                continue;
            }
            const Io* target = m_.io(link->end);
            if (!target)
                continue;
            emit(Op::IoSet, io_row(link->end));
            const BehaviorId next = target->owner;
            if (!is_in(*target) || next == graph || !m_.behavior(next))
                continue;
            const std::uint32_t nrow = behavior_row(next);
            emit(Op::FlagSet, nrow, bf::Active);
            emit(Op::FlagTest, nrow, bf::Reserved0);
            const std::uint32_t queued = branch(Op::BranchTrue, 0);
            emit(Op::FlagSet, nrow, bf::Reserved0);
            emit(Op::Insert, nrow);
            patch(queued);
            add_unique(subs, next);
        }
        patch(skip);
    }
}

}  // namespace

std::variant<Unit, Refusal> lower(const Module& m, const value::Values& values, BehaviorId root) {
    return Lowerer(m, values, root).run();
}

}  // namespace reck2::lean
