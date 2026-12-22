#include "reck2/lean/driver.hpp"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <utility>

namespace reck2::lean {

using program::BehaviorId;
using state::BehaviorRecord;

Driver::Driver(interp::Interpreter& interp, Cache& cache, Options options)
    : interp_(interp), cache_(cache), options_(options), executor_(interp) {
    interp_.set_graph_executor(this);
    interp_.store().set_listener(this);
}

Driver::~Driver() {
    interp_.set_graph_executor(nullptr);
    interp_.store().set_listener(nullptr);
}

std::int32_t Driver::execute_graph(BehaviorRecord& graph) {
    ++counts_.executes;
    const std::size_t base = executor_.frames().size();
    if (check_ && base == 0)
        check_store();
    const std::size_t n = graph.id.index;
    const Instance* instance = n < instances_.size() ? instances_[n].get() : nullptr;
    if (!instance) {
        ++counts_.on_the_spot;
        instance = &install(graph, {});
    }
    if (check_) {
        if (instance->records.behaviors[0] != &graph)
            ++counts_.disagreements;
        check(*instance);
    }
    executor_.start(*instance, graph);
    while (!executor_.run(base))
        go_on();
    if (base == 0)
        out_.clear();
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
    const Instance& instance = install(*f.graph, queued);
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
const Instance& Driver::install(BehaviorRecord& graph, std::span<BehaviorRecord* const> queued) {
    Reading r = read(interp_.module(), graph, queued, options_);
    auto made = std::make_unique<Instance>(link(cache_.get(std::move(r.source)), std::move(r.records), interp_));
    if (!graph.id)  // destroyed while it executes: this is for the rest of that Execute, an empty graph's
        return *out_.emplace_back(std::move(made));
    const std::size_t n = graph.id.index;
    if (n >= instances_.size())
        instances_.resize(n + 1);
    take_out(instances_[n]);
    instances_[n] = std::move(made);
    return *instances_[n];
}

void Driver::take_out(std::unique_ptr<Instance>& instance) {
    if (instance && !executor_.frames().empty())
        out_.push_back(std::move(instance));
    instance.reset();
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
