#include "reck2/lean/driver.hpp"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <utility>

namespace reck2::lean {

using program::BehaviorId;
using state::BehaviorRecord;

namespace {

std::vector<const void*> records_of(const Instance& in) {
    std::vector<const void*> all(in.records.behaviors.begin(), in.records.behaviors.end());
    all.insert(all.end(), in.records.ios.begin(), in.records.ios.end());
    all.insert(all.end(), in.records.links.begin(), in.records.links.end());
    return all;
}

}  // namespace

Driver::Driver(interp::Interpreter& interp, Cache& cache, Options options)
    : interp_(interp), cache_(cache), options_(options), executor_(interp) {
    interp_.set_graph_executor(this);
    interp_.store().set_listener(this);
}

Driver::~Driver() {
    interp_.set_graph_executor(nullptr);
    reading(nullptr);
    interp_.store().set_listener(nullptr);
}

std::int32_t Driver::execute_graph(BehaviorRecord& graph) {
    ++counts_.executes;
    const std::size_t base = executor_.frames().size();
    if (check_ && base == 0)
        check_store();
    const std::size_t n = graph.id.index;
    Instance* instance = n < instances_.size() ? instances_[n].get() : nullptr;
    if (!instance) {
        ++counts_.on_the_spot;
        instance = &install(graph, {});
    }
    if (check_) {
        if (instance->records.behaviors[0] != &graph)
            ++counts_.disagreements;
        check(*instance);
    }
    const bool generic = base != 0 || instance->shared;
    if (generic) {
        executor_.forget(*instance);
        if (instance->shared)
            for (const void* const r : records_of(*instance))
                forget_holders(r, instance);
    }
    executor_.start(*instance, graph, generic);
    while (!executor_.run(base))
        go_on();
    counts_.disagreements += executor_.take_wrong_rests();
    if (base == 0) {
        for (const std::uint32_t p : std::exchange(passing_, {})) {
            take_out(instances_[p]);
            to_make_.push_back(interp_.module().as_behavior(interp_.module().entry(p)));
        }
        out_.clear();
    }
    return executor_.result();
}

// The top frame stopped: an edit during the call in progress made it the
// driver's, or its stack holds a behaviour its code has nothing for (a kernel
// put it there). Its graph as it is now is compiled with what this Execute
// still holds, and it goes on at the same place. The frames below it are of
// the same instance or their own; each comes here in its turn.
void Driver::go_on() {
    state::Store& store = interp_.store();
    Frame f = executor_.frames().back();
    std::vector<BehaviorId>& stack = f.graph->stack;
    BehaviorRecord* const child = store.behavior(f.child);  // none also when it destroyed itself
    if (!child && !stack.empty() && !store.behavior(stack.back()) && f.pops <= f.limit) {
        stack.pop_back();  // a behaviour that is gone: popped and counted, nothing runs
        ++f.pops;
    }
    std::vector<BehaviorRecord*> queued;
    if (child)
        queued.push_back(child);
    for (const BehaviorId b : stack)
        if (BehaviorRecord* const s = store.behavior(b))
            queued.push_back(s);

    ++counts_.stops;
    forget_holders(f.graph, nullptr);  // this Execute goes on where they do not see it
    Instance& instance = install(*f.graph, queued);
    const Source::Behavior& source = instance.compiled->source.behaviors[0];
    if (f.graph->id && source.subs != source.children)
        passing_.push_back(f.graph->id.index);
    f.instance = &instance;
    f.procedure = &instance.compiled->code.procedures[0];
    f.next = f.procedure->loop;
    if (child)
        for (const Procedure::Sub& s : f.procedure->subs)
            if (instance.records.behaviors[s.behavior] == child)
                f.next = s.after;
    f.child = {};
    executor_.frames().back() = f;
}

// Reads the graph, takes its code from the cache, which compiles it when it
// has none, and links it. `queued`: see read().
Instance& Driver::install(BehaviorRecord& graph, std::span<BehaviorRecord* const> queued) {
    Reading r = read(interp_.module(), graph, queued, options_);
    auto made = std::make_unique<Instance>(link(cache_.get(std::move(r.source)), std::move(r.records), interp_));
    if (!graph.id)  // destroyed while it executes: this is for the rest of that Execute, an empty graph's
        return *out_.emplace_back(std::move(made));
    const std::size_t n = graph.id.index;
    if (n >= instances_.size())
        instances_.resize(n + 1);
    take_out(instances_[n]);
    instances_[n] = std::move(made);
    hold(*instances_[n]);
    return *instances_[n];
}

void Driver::take_out(std::unique_ptr<Instance>& instance) {
    if (!instance)
        return;
    executor_.forget(*instance);
    let_go(*instance);
    if (!executor_.frames().empty())
        out_.push_back(std::move(instance));
    instance.reset();
}

// Notes the records of a new instance. Of two that share one, the one whose
// graph the other holds is shared; both, when neither holds the other's.
void Driver::hold(Instance& in) {
    const auto holds = [](const Instance& a, const Instance& b) {
        const auto& list = a.records.behaviors;
        return std::find(list.begin(), list.end(), b.records.behaviors[0]) != list.end();
    };
    const std::vector<Body>& bodies = in.compiled->code.bodies;
    in.shared = !bodies.empty() && bodies[0].refusal == Refusal::Outside;
    for (const void* const r : records_of(in)) {
        const auto [first, last] = holders_.equal_range(r);
        for (auto it = first; it != last; ++it) {
            Instance& other = *it->second;
            const bool around = holds(in, other);
            const bool inside = holds(other, in);
            in.shared |= inside || !around;
            if (!other.shared && (around || !inside)) {
                executor_.forget(other);
                other.shared = true;
            }
        }
        holders_.emplace(r, &in);
    }
}

void Driver::let_go(const Instance& in) {
    for (const void* const r : records_of(in)) {
        const auto [first, last] = holders_.equal_range(r);
        const auto it = std::find_if(first, last, [&in](const auto& h) { return h.second == &in; });
        if (it != last)
            holders_.erase(it);
    }
}

void Driver::forget_holders(const void* record, const Instance* but) {
    const auto [first, last] = holders_.equal_range(record);
    for (auto it = first; it != last; ++it)
        if (it->second != but)
            executor_.forget(*it->second);
}

// Whether `record` is the block whose call is in progress. What it does to
// itself is no news: the call expects it.
bool Driver::called(const void* record) const {
    const std::vector<Frame>& frames = executor_.frames();
    return record && !frames.empty() && interp_.store().behavior(frames.back().child) == record;
}

void Driver::touched(const void* record, const BehaviorRecord* owner) {
    if (called(owner))
        return;
    if (record) {
        forget_holders(record, nullptr);
        return;
    }
    for (const std::unique_ptr<Instance>& instance : instances_)
        if (instance)
            executor_.forget(*instance);
}

void Driver::reading(const void* record) {
    if (in_store_check_ || called(record))
        return;
    if (record) {
        const auto [first, last] = holders_.equal_range(record);
        for (auto it = first; it != last; ++it)
            executor_.write_out(*it->second);
        return;
    }
    for (const std::unique_ptr<Instance>& instance : instances_)
        if (instance)
            executor_.write_out(*instance);
}

const Instance* Driver::instance(BehaviorId graph) const {
    return graph.index < instances_.size() ? instances_[graph.index].get() : nullptr;
}

void Driver::prepare() {
    for (const BehaviorId b : std::exchange(to_make_, {})) {
        BehaviorRecord* const graph = interp_.store().behavior(b);
        if (!graph || graph->runs != state::Runs::Graph || (b.index < instances_.size() && instances_[b.index]))
            continue;
        ++counts_.batch;
        install(*graph, {});
    }
}

void Driver::added(BehaviorId script) {
    to_make_.push_back(script);
}

void Driver::changed(std::span<const void* const> records) {
    if (in_store_check_)
        ++counts_.disagreements;
    for (std::unique_ptr<Instance>& instance : instances_) {
        if (instance && instance->uses(records)) {
            ++counts_.taken_out;
            to_make_.push_back(instance->records.behaviors[0]->id);  // none when it is gone
            take_out(instance);
        }
    }
    for (Frame& f : executor_.frames())
        if (f.instance->uses(records))
            f.next = StopPosition;
}

void Driver::set_check(bool on) {
    check_ = on;
    executor_.set_check(on ? [this](const Instance& instance) { check(instance); } : Executor::Check());
}

// The store follows the module already: a sync finds nothing to do.
void Driver::check_store() {
    in_store_check_ = true;
    interp_.store().sync(interp_.module());
    in_store_check_ = false;
}

void Driver::check(const Instance& instance) {
    const Source& source = instance.compiled->source;
    std::vector<BehaviorRecord*> subs;
    for (const std::uint32_t s : source.behaviors[0].subs)
        subs.push_back(instance.records.behaviors[s]);
    const Reading now = read(interp_.module(), *instance.records.behaviors[0], subs, options_);
    if (!(now.source == source) || !(now.records == instance.records))
        ++counts_.disagreements;
}

}  // namespace reck2::lean
