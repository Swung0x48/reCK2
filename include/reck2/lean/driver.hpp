#pragma once

// The driver (docs/spec/lean-code.md section 7): decides when a graph is
// compiled, installs what comes out, and goes on where an execution stopped.
// One per host object.
//
// A graph Execute from outside (a script by its host, any graph by a block)
// runs the instance installed for that graph; its sub-graphs run inside the
// same instance. The host tells it the graphs that will be run (added()), and
// prepare() makes theirs, and those of graphs whose instance went, in a batch
// before a script phase. A graph that still has none is given one there and
// then.
//
// Nothing asks at run time whether an instance is still right. Whoever changes
// a record's program part, or takes a record away, says so (changed()), and
// that takes effect at once: every instance that uses the record is taken out,
// so the graph has none until the driver makes it anew, and every Execute in
// progress on such an instance gets the driver as its continuation. Both only
// ever go that way; only the driver turns them back, by installing. The
// Execute then goes on in code of the graph as it is now, at the same place.
//
// The check mode, for tests: at the start of an Execute from outside and
// before and after a call the instance is compared with a new reading of its
// graph. A difference is one nobody told, and is counted.
//
// It asks the Host, besides what reader.hpp and executor.hpp name:
//
//   slot(b): a small number no other living behaviour has
//   lives(b): it was not destroyed; a graph in execution may have been, and
//       reads as an empty one then
//   queued(graph): its stack, the top last; null for one that is gone
//   touched(): the check mode is about to read; what the host remembers of
//       what it was told may be wrong

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

#include "reck2/lean/cache.hpp"
#include "reck2/lean/executor.hpp"
#include "reck2/lean/reader.hpp"

namespace reck2::lean {

struct Counts {
    std::uint64_t executes = 0;       // graph Executes from outside
    std::uint64_t batch = 0;          // instances made by prepare()
    std::uint64_t on_the_spot = 0;    // ... at an Execute that found none
    std::uint64_t stops = 0;          // ... to go on after a stop
    std::uint64_t taken_out = 0;      // instances taken out because something changed
    std::uint64_t checks = 0;         // of the check mode
    std::uint64_t disagreements = 0;
    std::int64_t compile_ns = 0;  // reading graphs and finding or making their code
    std::int64_t link_ns = 0;     // making instances of it
};

template <typename Host>
class Driver {
public:
    using Behavior = typename Host::Behavior;
    using Id = typename Host::Id;

    // The host and the cache outlive the driver.
    Driver(Host& host, Cache& cache, Options options = {})
        : host_(host), cache_(cache), options_(options), executor_(host) {}
    Driver(const Driver&) = delete;
    Driver& operator=(const Driver&) = delete;

    std::int32_t execute(Behavior& graph);
    void prepare();
    void added(Id graph) { to_make_.push_back(graph); }
    void changed(const void* record);
    void all_changed();

    // Compares at every `every`-th occasion; 0: never.
    void set_check(std::uint64_t every);
    // A difference the host's own check found.
    void disagree() { ++counts_.disagreements; }

    const Counts& counts() const { return counts_; }
    std::uint64_t executes() const { return executor_.executes(); }  // graph Executes, those of sub-graphs too
    bool executing() { return !executor_.frames().empty(); }
    bool uses(const void* record) const { return users_.contains(record); }

private:
    // One installed instance: its graph's place in instances_ and its name.
    struct Made : Instance<Host> {
        std::size_t slot = 0;
        Id graph{};
        bool in_users = false;
    };

    void check(const Instance<Host>& instance);
    const Instance<Host>& install(Behavior& graph, std::span<Behavior* const> queued);
    void take_out(Made& made);
    void forget(Made& made);
    void go_on();

    template <typename F>
    static void each_record(const Instance<Host>& in, const F& f) {
        for (const void* r : in.records.behaviors)
            f(r);
        for (const void* r : in.records.ios)
            f(r);
        for (const void* r : in.records.links)
            f(r);
    }

    Host& host_;
    Cache& cache_;
    Options options_;
    Executor<Host> executor_;
    std::vector<std::unique_ptr<Made>> instances_;           // by the graph's slot; none: to be made
    std::vector<std::unique_ptr<Made>> out_;                 // taken out, but a frame may use them still
    std::unordered_multimap<const void*, Made*> users_;  // the instances that use a record
    std::vector<Id> to_make_;                                // for the next prepare()
    Counts counts_;
    std::uint64_t check_every_ = 0;
};

template <typename Host>
std::int32_t Driver<Host>::execute(Behavior& graph) {
    ++counts_.executes;
    const std::size_t base = executor_.frames().size();
    const std::size_t n = host_.slot(graph);
    const Instance<Host>* instance = n < instances_.size() ? instances_[n].get() : nullptr;
    if (!instance) {
        ++counts_.on_the_spot;
        instance = &install(graph, {});
    }
    if (check_every_ != 0) {
        if (instance->records.behaviors[0] != &graph)
            ++counts_.disagreements;
        check(*instance);
    }
    executor_.start(*instance, graph);
    while (!executor_.run(base))
        go_on();
    if (base == 0 && !out_.empty()) {
        for (const std::unique_ptr<Made>& made : out_)
            forget(*made);
        out_.clear();
    }
    return executor_.result();
}

// The top frame stopped: an edit during the call in progress made it the
// driver's, or its stack holds a behaviour its code has nothing for (a block
// put it there). Its graph as it is now is compiled with what this Execute
// still holds, and it goes on at the same place. The frames below it are of
// the same instance or their own; each comes here in its turn.
template <typename Host>
void Driver<Host>::go_on() {
    Frame<Host> f = executor_.frames().back();
    Behavior* const child = host_.find(f.child);  // none also when it destroyed itself
    std::vector<Behavior*> queued = host_.queued(*f.graph);
    if (!child && !queued.empty() && !queued.back() && f.pops <= f.limit) {
        host_.pop(*f.graph);  // a behaviour that is gone: popped and counted, nothing runs
        ++f.pops;
    }
    std::erase(queued, nullptr);
    if (child)
        queued.insert(queued.begin(), child);

    ++counts_.stops;
    const Instance<Host>& instance = install(*f.graph, queued);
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
// has none, and links it. `queued`: see Reader::read().
template <typename Host>
const Instance<Host>& Driver<Host>::install(Behavior& graph, std::span<Behavior* const> queued) {
    using Clock = std::chrono::steady_clock;
    const Clock::time_point start = Clock::now();
    Reading<Host> r = Reader<Host>::read(host_, graph, queued, options_);
    std::shared_ptr<const Compiled> code = cache_.get(std::move(r.source));
    const Clock::time_point compiled = Clock::now();

    auto owned = std::make_unique<Made>();
    Made& made = *owned;
    static_cast<Instance<Host>&>(made) = link(host_, std::move(code), std::move(r.records));
    each_record(made, [&](const void* record) { users_.emplace(record, &made); });
    made.in_users = true;
    if (!host_.lives(graph)) {  // destroyed while it executes: this is for the rest of that Execute, an empty graph's
        out_.push_back(std::move(owned));
    } else {
        made.slot = host_.slot(graph);
        made.graph = host_.id(graph);
        if (made.slot >= instances_.size())
            instances_.resize(made.slot + 1);
        if (instances_[made.slot])
            take_out(*instances_[made.slot]);
        instances_[made.slot] = std::move(owned);
    }
    counts_.compile_ns += std::chrono::nanoseconds(compiled - start).count();
    counts_.link_ns += std::chrono::nanoseconds(Clock::now() - compiled).count();
    return made;
}

// From now on nothing starts on it, and no frame goes on in it.
template <typename Host>
void Driver<Host>::take_out(Made& made) {
    forget(made);
    if (made.slot >= instances_.size() || instances_[made.slot].get() != &made)
        return;  // out already
    if (executing())
        out_.push_back(std::move(instances_[made.slot]));
    instances_[made.slot].reset();
}

template <typename Host>
void Driver<Host>::forget(Made& made) {
    if (!std::exchange(made.in_users, false))
        return;
    each_record(made, [&](const void* record) {
        const auto [first, last] = users_.equal_range(record);
        for (auto it = first; it != last; ++it) {
            if (it->second == &made) {
                users_.erase(it);
                break;
            }
        }
    });
    for (Frame<Host>& f : executor_.frames())
        if (f.instance == &made)
            f.next = StopPosition;
}

template <typename Host>
void Driver<Host>::prepare() {
    for (const Id id : std::exchange(to_make_, {})) {
        Behavior* const graph = host_.find(id);
        if (!graph || !host_.is_graph(*graph))
            continue;
        const std::size_t n = host_.slot(*graph);
        if (n < instances_.size() && instances_[n])
            continue;
        ++counts_.batch;
        install(*graph, {});
    }
}

template <typename Host>
void Driver<Host>::changed(const void* record) {
    for (auto it = users_.find(record); it != users_.end(); it = users_.find(record)) {
        ++counts_.taken_out;
        to_make_.push_back(it->second->graph);
        take_out(*it->second);
    }
}

template <typename Host>
void Driver<Host>::all_changed() {
    while (!users_.empty())
        changed(users_.begin()->first);
}

template <typename Host>
void Driver<Host>::set_check(std::uint64_t every) {
    check_every_ = every;
    if (every != 0)
        executor_.set_check([this](const Instance<Host>& instance) { check(instance); });
    else
        executor_.set_check({});
}

template <typename Host>
void Driver<Host>::check(const Instance<Host>& instance) {
    if (++counts_.checks % check_every_ != 0)
        return;
    host_.touched();
    const Source& source = instance.compiled->source;
    Behavior& graph = *instance.records.behaviors[0];
    if (!host_.lives(graph))
        return disagree();
    std::vector<Behavior*> subs;
    for (const std::uint32_t s : source.behaviors[0].subs)
        if (Behavior* const b = instance.records.behaviors[s]; host_.lives(*b))
            subs.push_back(b);
    const Reading<Host> now = Reader<Host>::read(host_, graph, subs, options_);
    if (!(now.source == source) || !(now.records == instance.records))
        disagree();
}

}  // namespace reck2::lean
