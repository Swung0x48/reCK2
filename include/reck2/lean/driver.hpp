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
// An instance with bodies keeps where its graphs stand and may owe the host's
// state (executor.hpp), so a write or a read of a record by anyone else is news
// to the instance that holds it (touched(), reading()): the host hears of it
// for all records, or watches the behaviors it is given. Two instances can hold
// the same record (a block executes a graph inside a script, a link leads into
// another script): then only the one around the other keeps anything
// (Instance::shared). An Execute inside another one runs the generic code.
// Without bodies (Options::generic_only) nothing is kept: the host need not say
// either, and no instance is shared.
//
// Native code (NativeCode, executor.hpp) runs an instance the host has given
// some, in prepare(), once the state lies in the script's block: only an
// outermost Execute of an instance that is not shared and whose graphs are all
// at rest. Any other Execute runs as without it. A message takes `at_rest` back
// and nothing else asks. What the code goes by besides the graph is the host's
// to watch: drop_native() when it no longer holds. An instance that prepare()
// finds native code for gets no other until something needs it
// (Executor::need_code); every other one gets it when it is made.
//
// The check mode, for tests: at the start of an Execute from outside and
// before and after a call the instance is compared with a new reading of its
// graph; at every start of a body its Rest, and after every call a body makes
// what it holds in its place, with a look at the host. A difference is one
// nobody told, and is counted.
//
// It asks the Host, besides what reader.hpp and executor.hpp name:
//
//   slot(b): a small number no other living behavior has
//   lives(b): it was not destroyed; a graph in execution may have been, and
//       reads as an empty one then
//   queued(graph): its stack, the top last; null for one that is gone
//   look_anew(): the check mode is about to read; what the host remembers of
//       what it was told may be wrong
//   made(ns): an instance or its interpreted code was made, reading, compiling
//       and linking the graph took that long; whoever times scripts is not to
//       count it as theirs
//   pack(instance): a host that owns the state puts that of the instance's
//       script into its block (lean/layout.hpp); no Execute is in progress
//   has_children(instance): of such a host, whether the state of the children
//       of every graph with a body, or that could have one, is where the body
//       and native code look for it; else generic code runs it
//   Watch(driver, instance), one per instance, watch(b, Watch), unwatch(b,
//       Watch): whoever writes or reads scheduling state of b tells `instance`,
//       until b is another's or let go; for a host that hears of it by behavior

#include <algorithm>
#include <bitset>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "reck2/lean/cache.hpp"
#include "reck2/lean/executor.hpp"
#include "reck2/lean/reader.hpp"
#include "reck2/lean/users.hpp"

namespace reck2::lean {

struct Counts {
    std::uint64_t executes = 0;       // graph Executes from outside
    std::uint64_t batch = 0;          // instances made by prepare()
    std::uint64_t on_the_spot = 0;    // ... at an Execute that found none
    std::uint64_t stops = 0;          // ... to go on after a stop
    std::uint64_t taken_out = 0;      // instances taken out because something changed
    std::uint64_t checks = 0;         // of the check mode
    std::uint64_t disagreements = 0;
    std::uint64_t touched = 0;  // told that somebody else writes scheduling state
    std::uint64_t reading = 0;  // ... reads it
    std::int64_t compile_ns = 0;  // reading graphs and finding or making what there is of them; without Interpreted
    std::int64_t link_ns = 0;     // making instances of it
};

template <typename Host>
class Driver {
public:
    using Behavior = typename Host::Behavior;
    using Id = typename Host::Id;

    // The host and the cache outlive the driver.
    Driver(Host& host, Cache& cache, Options options = {})
        : host_(host), cache_(cache), options_(options), executor_(host) {
        options_.owned = OwnsState<Host>;
    }
    Driver(const Driver&) = delete;
    Driver& operator=(const Driver&) = delete;

    std::int32_t execute(Behavior& graph) { return execute(graph, instance(graph)); }
    // ... by whoever has asked for its instance already.
    std::int32_t execute(Behavior& graph, Instance<Host>* has);
    // `packed(Instance&)` is called for each instance of a host that owns the state once that lies in its block, one
    // without native code: the time to give it some. True: it will be added() again before it runs, so it is not given
    // interpreted code in the meantime.
    template <typename F>
    void prepare(const F& packed);
    void prepare() {
        prepare([](Instance<Host>&) { return false; });
    }
    bool prepared() const { return to_make_.empty(); }  // prepare() has nothing to do
    // The instance's native code no longer holds; prepare() asks for some again. If it runs, it is left, and is there
    // until its run ends.
    void drop_native(Instance<Host>& instance);
    // Indexed native code shares the linked body's queues and sparse input and delay indexes.
    Host& bind_indexed(Instance<Host>& instance) {
        executor_.need_code(instance);
        return host_;
    }
    // The native code of an instance, from inside its run.
    void native_call(std::uint32_t behavior) { executor_.native_call(behavior); }
    bool native_kernel(std::uint32_t behavior, KernelResult& result) { return executor_.native_kernel(behavior, result); }
    // native::Host::left and never_ends: the rest of the graph's Execute in generic code. Whether it stays active.
    bool native_left(std::uint32_t graph, std::uint32_t child, std::uint64_t opened, bool again);
    bool native_never_ends(std::uint32_t graph);
    // The site or call in progress broke off, and the run with it: all it had begun ends as if that block had returned
    // and does not run on. Whether the script stays active.
    bool native_faulted(std::uint64_t opened);
    // For tests: the native code is left at the call in progress, as if somebody had written its state.
    void leave_native() { executor_.leave_native(); }

    // What the host tells it; a record is one of its behaviors, ports and
    // links, by address.
    void added(Id graph) { to_make_.push_back(graph); }
    void changed(const void* record);
    // An edit of the script with this root: every instance with a behavior of
    // it is taken out. For a host that gives the slot of a behavior's root, root(b).
    void edited(std::size_t root);
    // Somebody else is about to write scheduling state of `record`, to do with
    // the behavior `owner` (none: with more than one); null: of anything.
    void touched(const void* record, const Behavior* owner);
    // Whether `b` is in its call: what touches it now is no news.
    bool called(Id b) const { return b && executing() && executor_.frames().back().child == b; }
    // ... to read it.
    void reading(const void* record);
    // The same of a behavior the instance watches.
    void touched(Instance<Host>& instance);
    void reading(Instance<Host>& instance);

    // Compares at every `every`-th occasion; 0: never.
    void set_check(std::uint64_t every);
    void set_leave_every(std::uint64_t n) { executor_.set_leave_every(n); }  // see there
    // A difference the host's own check found.
    void disagree() { ++counts_.disagreements; }

    const Counts& counts() const { return counts_; }
    const Generic& generic() const { return executor_.generic(); }
    const Calls& calls() const { return executor_.calls(); }
    const Interpreted& interpreted() const { return executor_.interpreted(); }  // the instances that were given interpreted code
    std::uint64_t executes() const { return executor_.executes(); }  // graph Executes, those of sub-graphs too
    bool executing() const { return !executor_.frames().empty(); }
    std::uint64_t natives() const { return executor_.natives(); }
    // Between two Executes: whether every graph of it stands where a body can start.
    bool at_rest(Instance<Host>& instance) {
        if (executing() || instance.shared || !executor_.native_ready(instance))
            return false;
        if (!instance.native)
            instance.at_rest = false;  // its bodies do not keep that up
        return true;
    }
    // Between two Executes: the graphs that are known to be at rest, and the same of such a state that was put back.
    template <typename F>
    void each_at_rest(const F& f) const {
        for (const Made* const made : installed_)
            if (made->at_rest)
                f(made->graph);
    }
    void put_to_rest(Id graph) {
        if (Instance<Host>* const made = instance(graph))
            executor_.put_to_rest(*made);
    }
    // The instance the graph has now; none: nullptr.
    Instance<Host>* instance(Behavior& graph) const { return installed(graph); }
    // The same by the graph's name alone.
    Instance<Host>* instance(Id graph) const {
        const std::size_t n = Host::slot(graph);
        Made* const made = n < instances_.size() ? instances_[n].get() : nullptr;
        return made && made->graph == graph ? made : nullptr;
    }

private:
    // One installed instance: its graph's place in instances_ and its name.
    struct Made : Instance<Host> {
        explicit Made(Driver& driver) : watch(driver, *this) {}

        typename Host::Watch watch;
        std::size_t slot = 0;
        std::size_t place = 0;  // in installed_
        Id graph{};
        std::vector<std::size_t> roots;  // of its behaviors, by slot
        bool in_users = false;
        bool watching = false;
        bool packed = false;
        bool native_gone = false;  // since the last prepare()
        bool for_stop = false;     // made by go_on(): its code knows what that Execute held
    };

    static Way why_not_native(const Made& made, bool nested);
    void check(const Instance<Host>& instance);
    Made* installed(Behavior& graph) const;
    bool is_installed(const Made& made) const;
    // `code`: with its interpreted code; without, prepare() sees to that.
    Made& install(Behavior& graph, std::span<Behavior* const> queued, bool code = true);
    void take_out(Made& made);
    void hold(Made& made);
    void find_shared(Made& made);
    bool leads_outside(const Made& made) const;
    void let_go(Made& made);
    void forget_users(const void* record, const Made* but);
    bool called(const void* record) const;  // the same of a record
    void go_on();
    static std::size_t bit_of(const void* record) {
        return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(record)) * 0x9e3779b97f4a7c15u >> 48;
    }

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
    std::vector<std::unique_ptr<Made>> instances_;       // by the graph's slot; none: to be made
    std::vector<Made*> installed_;                       // those of them that there are, in no order
    std::vector<std::unique_ptr<Made>> out_;             // taken out, but a frame may use them still
    Users<const void*, Made> users_;                     // the instances that use a record
    std::bitset<1 << 16> named_;  // by bit_of, the keys of users_ and a few more: most edits are of no record in use
    Users<std::size_t, Made> of_root_;                   // the instances with behaviors of a root, by its slot
    std::vector<Id> to_make_;                            // for the next prepare()
    Counts counts_;
    std::uint64_t check_every_ = 0;
};

template <typename Host>
std::int32_t Driver<Host>::execute(Behavior& graph, Instance<Host>* has) {
    ++counts_.executes;
    const std::size_t base = executor_.frames().size();
    Made* made = static_cast<Made*>(has);
    if (!made) {
        ++counts_.on_the_spot;
        made = &install(graph, {});
        if constexpr (OwnsState<Host>)
            to_make_.push_back(made->graph);  // its records lie loose until then
    }
    if (check_every_ != 0) {
        if (made->records.behaviors[0] != &graph)
            disagree();
        check(*made);
    }
    const bool native = base == 0 && !made->shared && made->native && executor_.native_ready(*made);
    if (made->ran)
        ++made->ran->by[static_cast<std::size_t>(native ? Way::Native : why_not_native(*made, base != 0))];
    if (native) {
        if (!executor_.run_native(*made, graph) && made->native_gone)
            made->native.reset();
    } else {
        if (!made->code)
            executor_.need_code(*made);
        const bool generic = base != 0 || made->shared;
        if (generic) {
            executor_.forget(*made);
            if (made->shared)
                each_record(*made, [&](const void* record) { forget_users(record, made); });
        }
        executor_.start(*made, graph, generic);
        while (!executor_.run(base))
            go_on();
    }
    counts_.disagreements += executor_.take_wrong_rests();
    if (base == 0 && !out_.empty()) {
        for (const std::unique_ptr<Made>& out : out_)
            let_go(*out);
        out_.clear();
    }
    return executor_.result();
}

// The generic code of the graph may stop as any other: it goes on in what the graph is now.
template <typename Host>
bool Driver<Host>::native_left(std::uint32_t graph, std::uint32_t child, std::uint64_t opened, bool again) {
    const std::size_t base = executor_.frames().size();
    executor_.resume_native(graph, child, opened, again);
    const Behavior& record = *executor_.frames().back().graph;
    while (!executor_.run(base))
        go_on();
    if (graph == 0)
        executor_.frames().back().result = executor_.result();
    return (host_.flags(record) & program::behavior_flags::Active) != 0;
}

// The graphs around it are left too: this one now has a stack no native code starts from.
template <typename Host>
bool Driver<Host>::native_never_ends(std::uint32_t graph) {
    executor_.leave_native(graph);
    return native_left(graph, None, 0, false);
}

template <typename Host>
bool Driver<Host>::native_faulted(std::uint64_t opened) {
    executor_.drop_native_calls();
    Instance<Host>& in = *executor_.frames().back().instance;
    executor_.need_code(in);
    ChildAt at = in.code->parent[executor_.native_header().at];
    executor_.leave_native(at.graph);
    bool active = native_left(at.graph, at.child, opened, false);
    while (at.graph != 0) {
        at = in.code->parent[in.code->procedures[at.graph].graph];
        active = native_left(at.graph, at.child, 0, active);
    }
    return active;
}

template <typename Host>
Way Driver<Host>::why_not_native(const Made& made, bool nested) {
    if (nested)
        return Way::Nested;
    if (made.shared)
        return Way::Shared;
    if (!made.native)
        return !made.packed ? Way::NotPacked : made.native_gone ? Way::TakenOut : Way::NoCode;
    return Way::NotAtRest;
}

// The top frame stopped: an edit during the call in progress made it the
// driver's, or its stack holds a behavior its code has nothing for (a block
// put it there). Its graph as it is now is compiled with what this Execute
// still holds, and it goes on at the same place. The frames below it are of
// the same instance or their own; each comes here in its turn.
template <typename Host>
void Driver<Host>::go_on() {
    Frame<Host> f = executor_.frames().back();
    Behavior* const child = host_.find(f.child);  // none also when it destroyed itself
    std::vector<Behavior*> queued = host_.queued(*f.graph);
    if (!child && !queued.empty() && !queued.back() && f.pops <= f.limit) {
        host_.pop(*f.graph);  // a behavior that is gone: popped and counted, nothing runs
        ++f.pops;
    }
    std::erase(queued, nullptr);
    if (child)
        queued.insert(queued.begin(), child);

    ++counts_.stops;
    forget_users(f.graph, nullptr);  // this Execute goes on where they do not see it
    Made& made = install(*f.graph, queued);
    made.for_stop = true;
    f.instance = &made;
    f.linked = &made.bodies[0];
    f.next = f.linked->procedure->loop;
    if (child)
        for (const Procedure::Sub& s : f.linked->procedure->subs)
            if (made.records.behaviors[s.behavior] == child)
                f.next = s.after;
    f.child = {};
    executor_.frames().back() = f;
}

template <typename Host>
typename Driver<Host>::Made* Driver<Host>::installed(Behavior& graph) const {
    const std::size_t n = host_.slot(graph);
    return n < instances_.size() ? instances_[n].get() : nullptr;
}

template <typename Host>
bool Driver<Host>::is_installed(const Made& made) const {
    return made.slot < instances_.size() && instances_[made.slot].get() == &made;
}

// Reads the graph, takes what there is of it from the cache, and links it.
// `queued`: see Reader::read().
template <typename Host>
typename Driver<Host>::Made& Driver<Host>::install(Behavior& graph, std::span<Behavior* const> queued, bool code) {
    using Clock = std::chrono::steady_clock;
    const Clock::time_point start = Clock::now();
    Reading<Host> r = Reader<Host>::read(host_, graph, queued, options_);
    std::shared_ptr<const Compiled> compiled = cache_.get(std::move(r.source));
    const Clock::time_point read = Clock::now();

    auto owned = std::make_unique<Made>(*this);
    Made& made = *owned;
    static_cast<Instance<Host>&>(made) = link(host_, std::move(compiled), std::move(r.records));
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
        made.place = installed_.size();
        installed_.push_back(&made);
    }
    const Clock::time_point linked = Clock::now();
    if (code)
        executor_.need_code(made);  // which says itself how long it took
    const Clock::time_point coded = Clock::now();
    hold(made);
    const auto holding = Clock::now() - coded;
    counts_.compile_ns += std::chrono::nanoseconds(read - start).count();
    counts_.link_ns += std::chrono::nanoseconds(linked - read + holding).count();
    host_.made(linked - start + holding);
    return made;
}

// From now on nothing starts on it, and no frame goes on in it.
template <typename Host>
void Driver<Host>::take_out(Made& made) {
    executor_.forget(made);
    let_go(made);
    if (!is_installed(made))
        return;  // out already
    installed_[made.place] = installed_.back();
    installed_[made.place]->place = made.place;
    installed_.pop_back();
    if (executing())
        out_.push_back(std::move(instances_[made.slot]));
    instances_[made.slot].reset();
}

// Notes the records of a new instance.
template <typename Host>
void Driver<Host>::hold(Made& made) {
    if (!options_.generic_only)
        find_shared(made);
    each_record(made, [&](const void* record) {
        users_.add(record, &made);
        named_.set(bit_of(record));
    });
    if constexpr (requires(Behavior& b) { host_.root(b); })
        for (const Behavior* const b : made.records.behaviors)
            if (const std::size_t root = host_.root(*b);
                std::find(made.roots.begin(), made.roots.end(), root) == made.roots.end()) {
                made.roots.push_back(root);
                of_root_.add(root, &made);
            }
    made.in_users = true;
    made.watching = is_installed(made) && !made.shared && !options_.generic_only;
    if (made.watching)
        for (Behavior* const b : made.records.behaviors)
            host_.watch(*b, made.watch);
}

// Whether a link of it leads into another graph, or another graph has the state of a child, which may have an instance or
// not. One that native code runs has no such links, or it could not be printed; one without code that has no native code
// either cannot be asked yet.
template <typename Host>
bool Driver<Host>::leads_outside(const Made& made) const {
    if (made.code && !made.code->bodies.empty() && made.code->bodies[0].refusal == Refusal::Outside)
        return true;
    if constexpr (OwnsState<Host>)
        return !host_.has_children(made);
    return false;
}

// Of two instances that hold the same record, the one whose graph the other
// holds is shared; both, when neither holds the other's. So is one that
// leads_outside().
template <typename Host>
void Driver<Host>::find_shared(Made& made) {
    const auto holds = [](const Made& a, const Made& b) {
        const auto& list = a.records.behaviors;
        return std::find(list.begin(), list.end(), b.records.behaviors[0]) != list.end();
    };
    made.shared = made.code && leads_outside(made);
    each_record(made, [&](const void* record) {
        users_.each(record, [&](Made& other) {
            if (!is_installed(made) || !is_installed(other))
                return;  // what is left of a destroyed graph's Execute
            const bool around = holds(made, other);
            const bool inside = holds(other, made);
            made.shared |= inside || !around;
            if (!other.shared && (around || !inside)) {
                executor_.forget(other);
                other.shared = true;
            }
        });
    });
}

template <typename Host>
void Driver<Host>::let_go(Made& made) {
    if (!std::exchange(made.in_users, false))
        return;
    each_record(made, [&](const void* record) { users_.remove(record, &made); });
    for (const std::size_t root : std::exchange(made.roots, {}))
        of_root_.remove(root, &made);
    if (made.watching)
        for (Behavior* const b : made.records.behaviors)
            host_.unwatch(*b, made.watch);
    for (Frame<Host>& f : executor_.frames())
        if (f.instance == &made)
            f.next = StopPosition;
}

template <typename Host>
void Driver<Host>::forget_users(const void* record, const Made* but) {
    users_.each(record, [&](Made& user) {
        if (&user != but)
            executor_.forget(user);
    });
}

// Whether `record` is the block whose call is in progress. What it does to
// itself is no news: the call expects it.
template <typename Host>
bool Driver<Host>::called(const void* record) const {
    return record && executing() && host_.find(executor_.frames().back().child) == record;
}

template <typename Host>
template <typename F>
void Driver<Host>::prepare(const F& packed) {
    for (const Id id : std::exchange(to_make_, {})) {
        Behavior* const graph = host_.find(id);
        if (!graph || !host_.is_graph(*graph))
            continue;
        if (const Made* const has = installed(*graph); !has || (has->for_stop && !executing())) {
            ++counts_.batch;
            install(*graph, {}, !OwnsState<Host> || executing());
        }
        if constexpr (OwnsState<Host>) {
            if (executing()) {
                to_make_.push_back(id);
                continue;
            }
            Made& made = *installed(*graph);
            made.packed = made.compiled->outline.layout.bytes != 0;
            if (made.packed)
                host_.pack(made);
            made.native_gone = false;
            const bool later = made.packed && !made.native && packed(static_cast<Instance<Host>&>(made));
            if (!made.code || made.wide) {
                if (!made.code && !made.native && !later)
                    executor_.need_code(made);
                made.shared = made.shared || leads_outside(made);
            }
        }
    }
}

template <typename Host>
void Driver<Host>::drop_native(Instance<Host>& instance) {
    Made& made = static_cast<Made&>(instance);
    executor_.forget(made);  // the bodies look where it left the graphs
    made.native_gone = true;
    if (!executing() || executor_.frames().front().instance != &made || !executor_.frames().front().native)
        made.native.reset();
    to_make_.push_back(made.graph);
}

template <typename Host>
void Driver<Host>::edited(std::size_t root) {
    while (Made* const made = of_root_.find(root)) {
        ++counts_.taken_out;
        to_make_.push_back(made->graph);
        take_out(*made);
    }
}

template <typename Host>
void Driver<Host>::changed(const void* record) {
    if (!named_.test(bit_of(record)))
        return;
    while (Made* const made = users_.find(record)) {
        ++counts_.taken_out;
        to_make_.push_back(made->graph);
        take_out(*made);
    }
}

template <typename Host>
void Driver<Host>::touched(const void* record, const Behavior* owner) {
    if (called(owner))
        return;
    ++counts_.touched;
    if (record) {
        users_.each(record, [&](Made& user) { executor_.forget(user, owner ? owner : record); });
        return;
    }
    for (Made* const made : installed_)
        executor_.forget(*made);
}

template <typename Host>
void Driver<Host>::reading(const void* record) {
    if (called(record))
        return;
    ++counts_.reading;
    if (record) {
        users_.each(record, [&](Made& user) { executor_.write_out(user); });
        return;
    }
    for (Made* const made : installed_)
        executor_.write_out(*made);
}

template <typename Host>
void Driver<Host>::touched(Instance<Host>& instance) {
    ++counts_.touched;
    executor_.forget(instance);
}

template <typename Host>
void Driver<Host>::reading(Instance<Host>& instance) {
    ++counts_.reading;
    executor_.write_out(instance);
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
    host_.look_anew();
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
