#include <algorithm>
#include <array>
#include <span>
#include <stdexcept>
#include <utility>

#include "reck2/lean/stencils.hpp"
#include "stencil_numbers.hpp"
#include "steps.hpp"

namespace reck2::lean {

namespace {

constexpr std::uint32_t Nowhere = Operations::Nowhere;

// The walk notes operations and labels, whose places are known at its end.
class Lister : GraphWalk<Lister> {
public:
    Lister(const Compiled& script, const Placement& placement, const FormSet& forms, bool counted)
        : GraphWalk(script, placement), forms_(forms), counted_(counted) {}

    Operations all() {
        out_.graphs.resize(bodies_.size());
        for (std::uint32_t p = 0; p < bodies_.size(); ++p)
            graph_begins_.push_back(label());
        for (std::uint32_t p = 0; p < bodies_.size(); ++p)
            graph(p);
        link();
        return std::move(out_);
    }

private:
    friend class GraphWalk<Lister>;
    using What = Arg::What;

    // An operation to be: its places are labels, and one that only goes on somewhere is none in the end.
    struct Item {
        Operations::Operation operation;
        bool jump = false;
        bool last = false;  // of a graph: nothing comes behind it
    };

    std::uint32_t label() {
        labels_.push_back(Nowhere);
        return static_cast<std::uint32_t>(labels_.size() - 1);
    }
    void bind(std::uint32_t label) {
        labels_[label] = static_cast<std::uint32_t>(items_.size());
        bound_ = true;
    }
    Item& add(std::uint32_t stencil, std::span<const std::int32_t> values = {}) {
        items_.push_back({{stencil, Nowhere, Nowhere, p_, static_cast<std::uint32_t>(out_.values.size())}});
        out_.values.insert(out_.values.end(), values.begin(), values.end());
        bound_ = false;
        return items_.back();
    }
    void go(std::uint32_t label) {
        if (bound_ || items_.back().last || items_.back().operation.next != Nowhere)
            add(0).jump = true;
        items_.back().operation.next = label;
    }
    std::int32_t value(Arg arg) const {
        const auto link = [&] { return body_->delays[arg.n].link; };
        switch (arg.what) {
        case What::Port: return static_cast<std::int32_t>(placement_.port(arg.n));
        case What::Countdown: return static_cast<std::int32_t>(placement_.countdown(link()));
        case What::Turns: return source_.links[link()].delay;
        case What::Child:
        case What::Bit:
        case What::Opened:
        case What::Delay: return static_cast<std::int32_t>(arg.n);
        }
        return 0;
    }

    // What the walk calls.
    void begin() {
        large_ = needs_large() ? forms_.large().value_or(0) : 0;
        Operations::Graph& g = out_.graphs[p_];
        g.at = placement_.graph(p_);
        g.queue = placement_.queue(p_);
        children_.clear();
        for (const Body::Child& child : body_->children) {
            children_.push_back(label());
            if (!body_->flat)
                g.priorities.push_back(child.priority);
        }
        g.children = children_;
        next_ = label();
        tail_ = label();
        bind(graph_begins_[p_]);
        add(large_ != 0 ? large_ + stencil_of(Large::Begin) : stencil_of(Fixed::Begin));
    }
    void end() {}
    void step(Step step, std::initializer_list<Arg> args) {
        add(large_ + stencil_of(step), {}).last = is_last(step);
        for (const Arg arg : args)
            out_.values.push_back(value(arg));
    }
    template <typename F>
    void when(Step condition, std::initializer_list<Arg> args, const F& inside) {
        const std::uint32_t behind = label();
        step(condition, args);
        items_.back().operation.other = behind;
        inside();
        bind(behind);
    }
    template <typename F>
    void when_any(const std::vector<std::uint32_t>& inputs, const F& inside) {
        const std::uint32_t first = label(), behind = label();
        for (const std::uint32_t io : inputs) {
            step(Step::Test, {{What::Port, io}});
            items_.back().operation.next = first;
        }
        items_.back().operation.other = behind;  // the others: the test that follows
        bind(first);
        inside();
        bind(behind);
    }
    void next() {
        bind(next_);
        Item& item = add(large_ != 0 ? large_ + stencil_of(Large::Next) : stencil_of(Fixed::Next));
        item.operation.other = tail_;
        item.last = true;
    }
    void child(std::uint32_t n) { bind(children_[n]); }
    void call(std::uint32_t n, const ChildCall& how) {
        const auto half = static_cast<std::int32_t>(placement_.graph(p_) + n / 32 * 4);  // of Graph::active: where its bit is
        if (large_ != 0)
            add(large_ + stencil_of(Large::LoadHalf), std::array{half});
        call_itself(n, how);
        if (large_ != 0)
            add(large_ + stencil_of(Large::StoreHalf), std::array{half});
    }
    void call_itself(std::uint32_t n, const ChildCall& call) {
        const Body::Child& child = body_->children[n];
        const auto number = static_cast<std::int32_t>(child.behavior);
        const std::array<std::int32_t, 3> own = {number, static_cast<std::int32_t>(n), static_cast<std::int32_t>(n)};
        switch (call.by) {
        case ChildCall::By::Graph:
            visited(Fixed::VisitedGraph, number);
            add(stencil_of(Fixed::CallGraph), own).operation.other = graph_begins_[child.procedure];
            break;
        case ChildCall::By::Kernel:
            add(stencil_of(Fixed::CallKernel), own);
            break;
        case ChildCall::By::Call:
            add(stencil_of(Fixed::Call), own);
            break;
        case ChildCall::By::Site: {
            const SiteShape& shape = *placement_.site(child.behavior);
            std::vector<std::int32_t> values;
            const std::vector<std::uint32_t> form = site_form(source_, child, n, shape, values).words();
            if (call.at_rest)
                for (const std::uint32_t io : source_.behaviors[child.behavior].outputs)
                    values.push_back(static_cast<std::int32_t>(placement_.port(io)));
            const std::uint32_t site = label();
            if (counted_ && call.at_rest)  // with an input on it is an ordinary call, which others count
                for (const std::uint32_t port : shape.ports) {
                    add(stencil_of(Step::Test), std::array{static_cast<std::int32_t>(port)}).operation.next = site;
                }
            visited(Fixed::VisitedSite, number);
            bind(site);
            add(*forms_.find(form), values);
            break;
        }
        }
    }
    void visited(Fixed stencil, std::int32_t behavior) {
        if (counted_)
            add(stencil_of(stencil), std::array{behavior});
    }
    void go_child(std::uint32_t n) { go(children_[n]); }
    void go_next() { go(next_); }
    void tail() { bind(tail_); }
    void waits(const std::vector<std::uint32_t>& delays) {
        step(Step::NoWaits, {});
        for (const std::uint32_t n : delays)
            add(stencil_of(Fixed::Waiting), std::array{value({What::Countdown, n})});
    }

    bool is_condition(std::uint32_t stencil) const {
        const std::optional<std::uint32_t> large = forms_.large();
        const std::uint32_t step = large && stencil >= *large ? stencil - *large : stencil;
        return step < step_table().size() && lean::is_condition(static_cast<Step>(step));
    }
    bool needs_large() const {
        const auto outputs = [this](const Body::Child& child) { return source_.behaviors[child.behavior].outputs.size(); };
        return body_->children.size() > 32 || body_->delays.size() > 32 ||
               std::ranges::any_of(body_->children, [&](const Body::Child& child) { return outputs(child) > 32; });
    }

    // Labels become numbers of operations; the jumps go.
    void link() {
        const auto behind_jumps = [this](std::uint32_t item) {
            while (items_[item].jump)
                item = labels_[items_[item].operation.next];
            return item;
        };
        std::vector<std::uint32_t> number;
        std::uint32_t count = 0;
        for (const Item& item : items_)
            number.push_back(item.jump ? count : count++);
        const auto place = [&](std::uint32_t label) { return number[behind_jumps(labels_[label])]; };
        for (std::uint32_t i = 0; i < items_.size(); ++i) {
            Item& item = items_[i];
            if (item.jump)
                continue;
            Operations::Operation& o = item.operation;
            const std::uint32_t behind = item.last ? Nowhere : number[behind_jumps(i + 1)];
            const bool condition = is_condition(o.stencil);
            o.next = o.next != Nowhere ? place(o.next) : behind;
            o.other = o.other != Nowhere ? place(o.other) : condition ? behind : Nowhere;
            out_.list.push_back(o);
        }
        for (std::uint32_t p = 0; p < out_.graphs.size(); ++p) {
            out_.graphs[p].begin = place(graph_begins_[p]);
            for (std::uint32_t& child : out_.graphs[p].children)
                child = place(child);
        }
    }

    const FormSet& forms_;
    const bool counted_;
    Operations out_;
    std::vector<Item> items_;
    std::vector<std::uint32_t> labels_;  // the item each stands before
    std::uint32_t large_ = 0;            // of a graph that needs them, the number of the first of large_stencils()
    bool bound_ = false;                 // a label stands behind the last item
    std::vector<std::uint32_t> graph_begins_, children_;  // labels
    std::uint32_t next_ = 0, tail_ = 0;
};

}  // namespace

Operations operations_of(const Compiled& script, const Placement& placement, const FormSet& forms, bool counted) {
    return Lister(script, placement, forms, counted).all();
}

Operations indexed_operations(const Compiled& script, const Placement& placement, const FormSet& forms, bool counted,
                              IndexedProgram& program) {
    using namespace native::regions;
    const auto index = [](std::size_t n) {
        if (n >= INT32_MAX)
            throw std::length_error("indexed stencil table exceeds the addressable range");
        return static_cast<Index>(n);
    };
    const auto& source = script.source;
    const auto& code = script.code();
    Operations out;
    out.graphs.resize(code.bodies.size());
    std::vector<Index> dispatch;
    const auto emit = [&](IndexedStep kind, Index graph, Index next = Nowhere, Index other = Nowhere) {
        const auto i = index(out.list.size());
        out.list.push_back({static_cast<Index>(kind), next, other, graph, index(out.values.size())});
        return i;
    };

    // First assign a single entry, dispatcher and tail to each procedure. Graph calls jump to
    // the child's entry. Its return stencil resumes the parent without a machine stack frame.
    Index first = 0;
    for (Index p = 0; p < out.graphs.size(); ++p) {
        if (p && p % RegionSize == 0)
            out.sections.push_back(index(out.list.size()));
        auto& g = out.graphs[p];
        g.at = placement.graph(p);
        const ChildAt parent = code.parent[code.procedures[p].graph];
        program.procedures.push_back({parent.graph, parent.child, first, g.at});
        first = index(first + code.bodies[p].children.size());
        g.begin = emit(IndexedStep::Begin, p);
        dispatch.push_back(emit(IndexedStep::Dispatch, p));
        const auto tail = emit(IndexedStep::Tail, p);
        out.list[g.begin].next = dispatch.back();
        out.list[dispatch.back()].other = tail;
        if (p == 0) {
            const auto end = emit(IndexedStep::End, p);
            out.list[tail].next = end;
        } else {
            const auto ret = emit(IndexedStep::Return, parent.graph, dispatch[parent.graph]);
            out.list[tail].next = ret;
            out.values.push_back(static_cast<std::int32_t>(parent.child));
            out.values.push_back(static_cast<std::int32_t>(program.procedures[parent.graph].first + parent.child));
        }
    }

    // The body's arcs preserve the output's own order. A large fan-out is data, never a chain
    // of branches that has to reach across the whole script.
    const auto output = [&](Index graph, Index io, const Body::Arc& arc) {
        const auto begin = index(program.targets.size());
        for (const Index l : arc) {
            const auto& link = source.links[l];
            if (link.delay) {
                program.targets.push_back({Target::Delay, l, 0});
            } else if (link.end != None) {
                const Index owner = source.ios[link.end].owner;
                if (owner == graph) {
                    program.targets.push_back({Target::Self, link.end, 0});
                } else {
                    const bool direct = source.behaviors[owner].shape.inputs <= Width;
                    program.targets.push_back({Target::Want, code.parent[owner].child, link.end, direct ? placement.port(link.end) : None});
                }
            }
        }
        program.outputs.push_back({begin, index(program.targets.size()), placement.port(io)});
    };
    for (Index p = 0; p < code.bodies.size(); ++p) {
        const Body& body = code.bodies[p];
        auto arc = body.inputs.size();
        for (Index n = 0; n < body.children.size(); ++n) {
            if (n % RegionSize == 0 && (out.sections.empty() || out.sections.back() != out.list.size()))
                out.sections.push_back(index(out.list.size()));
            const auto& child = body.children[n];
            const auto b = child.behavior;
            const auto& block = source.behaviors[b];
            const auto descriptor = index(program.children.size());
            const auto start = index(program.outputs.size());
            bool small = block.shape.outputs <= Width;
            for (const auto io : block.outputs) {
                output(code.procedures[p].graph, io, body.arcs[arc++]);
                small &= program.outputs.back().port != None;
            }
            program.children.push_back({b, start, 0, small ? index(block.outputs.size()) : None});

            const auto* shape = placement.site(b);
            const bool graph = child.procedure != None;
            const bool visit = counted && (shape || graph);
            const auto entry = index(out.list.size());
            if (visit) {
                emit(IndexedStep::Visit, p);
                out.values.push_back(static_cast<std::int32_t>(b));
            }
            auto target = graph ? out.graphs[child.procedure].begin : index(out.list.size());
            if (!graph) {
                emit(child.kernel ? IndexedStep::Kernel : IndexedStep::Call, p, dispatch[p]);
                std::vector<std::int32_t> values;
                if (shape) {
                    const auto form = site_form(source, child, n, *shape, values);
                    out.list.back().stencil = forms.find(form.words()).value();
                } else {
                    values = {static_cast<std::int32_t>(b), 0};
                }
                values[1] = static_cast<std::int32_t>(descriptor);
                out.values.insert(out.values.end(), values.begin(), values.end());
            }
            if (visit)
                out.list[entry].next = target;
            out.graphs[p].children.push_back(visit ? entry : target);
        }
    }
    if (out.sections.empty() || out.sections.back() != out.list.size())
        out.sections.push_back(index(out.list.size()));
    return out;
}

std::vector<std::uint32_t> without_stencil(const Compiled& script, const Placement& placement, const FormSet& forms) {
    std::vector<std::uint32_t> out;
    for (const Body& body : script.code().bodies)
        for (std::uint32_t n = 0; n < body.children.size(); ++n) {
            const Body::Child& child = body.children[n];
            const SiteShape* const shape = child.procedure == None ? site_of(script.source, placement, child.behavior) : nullptr;
            std::vector<std::int32_t> values;
            if (shape && !forms.find(site_form(script.source, child, n, *shape, values).words()))
                out.push_back(child.behavior);
        }
    return out;
}

}  // namespace reck2::lean
