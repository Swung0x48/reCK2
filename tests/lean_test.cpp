// Lean code against the reference interpreter: each case builds the same toy
// program several times, runs it in the reference interpreter in one VM and on
// lean code in the others (as it is; in the check mode; leaving the bodies at
// every place and at every second one; without a look at the store between the
// frames; with the blocks a body may call by a kernel called so), and compares
// every frame's return value, the stores and the kernel calls. Then the parts by
// themselves: the compiler, the cache, the driver, notifications, the signature
// table, and the printer.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "../src/blocks/stencil_code.hpp"
#include "reck2/interp/interpreter.hpp"
#include "reck2/interp/kernel.hpp"
#include "reck2/interp/manager.hpp"
#include "reck2/lean/cache.hpp"
#include "reck2/lean/code.hpp"
#include "reck2/lean/in_layout.hpp"
#include "reck2/lean/library.hpp"
#include "reck2/lean/native_steps.hpp"
#include "reck2/lean/print_cpp.hpp"
#include "reck2/lean/stencils.hpp"
#include "reck2/lean/signature.hpp"
#include "reck2/lean/source.hpp"
#include "reck2/program/edit.hpp"
#include "reck2/program/flags.hpp"
#include "reck2/program/program.hpp"
#include "reck2/reference/graph_interpreter.hpp"
#include "reck2/state/edits.hpp"
#include "reck2/state/mirror.hpp"
#include "reck2/state/store.hpp"
#include "reck2/value/types.hpp"
#include "reck2/vm/graph_driver.hpp"
#include "test.hpp"

#if defined(_MSC_VER)
#include <excpt.h>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#undef far  // names of ours
#undef near
#undef small
#endif

namespace fs = std::filesystem;
using namespace reck2::program;
using namespace reck2::interp;
using reck2::lean::Counts;
using reck2::state::Store;

namespace {

namespace bf = behavior_flags;
namespace native = reck2::lean::native;
using Body = std::function<std::int32_t(BlockContext&)>;

constexpr Guid ToyGuid{0x70790001, 0x00000001};

// Clears input 0, activates output 0: the usual building block.
int pass(BlockContext& c) {
    c.activate_input(0, false);
    c.activate_output(0);
    return block_result::Ok;
}

// A fault in a block as the runner of the game meets it (src/blocks/printed.cpp): with MSVC an access violation under a
// guard around the whole run, elsewhere, where nothing catches one, an exception in its place.
#if defined(_MSC_VER)
void fault() {
    *static_cast<volatile int*>(nullptr) = 0;
}
// False: a fault ended it.
bool guarded(native::Function function, const native::Frame& frame, bool& active) {
    __try {
        active = function(frame);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
#else
struct Fault {};
void fault() {
    throw Fault{};
}
bool guarded(native::Function function, const native::Frame& frame, bool& active) {
    try {
        active = function(frame);
        return true;
    } catch (Fault) {
        return false;
    }
}
#endif

// Runs printed or stitched code that has no sites, as the runner of the game does (src/blocks/printed.cpp).
class PrintedScript final : public reck2::lean::NativeCode, native::Host {
public:
    using Driver = reck2::lean::Driver<reck2::own::OwnHost>;
    using Instance = reck2::lean::Instance<reck2::own::OwnHost>;

    // `leave_every`: it is left at every so many-th return of a call; `by_fault`: by a fault, if the block is done anyway,
    // so that the fault changes nothing.
    PrintedScript(Driver& driver, const Instance& script, const native::Code& code, std::uint64_t leave_every, bool by_fault,
                  std::uint64_t& places)
        : NativeCode(script.records.behaviors[0]->memory), driver_(driver), script_(script), code_(code),
          leave_every_(leave_every), by_fault_(by_fault), places_(places) {}

    bool run(std::int32_t limit) override {
        const native::Frame frame{memory.get(), nullptr, nullptr, nullptr, this, limit};
        bool active = false;
        return guarded(code_.run, frame, active) ? active : driver_.native_faulted(0);
    }

private:
    std::uint64_t kernel(std::uint32_t behavior, bool& again) override {
        again = call(behavior);
        if (native::at<native::Header>(memory.get(), native::HeaderAt).changed != 0)
            return 0;
        const reck2::own::Node& node = *script_.records.behaviors[behavior];
        std::uint64_t opened = 0;
        for (std::uint32_t i = 0; i < node.record->shape.outputs; ++i)
            opened |= std::uint64_t{std::exchange(node.record->outputs()[i], 0u) != 0} << i;
        return opened;
    }
    bool call(std::uint32_t behavior) override {
        driver_.native_call(behavior);
        const bool again = script_.records.behaviors[behavior]->bits.active.on();
        if (leave_every_ != 0 && ++places_ % leave_every_ == 0) {
            if (by_fault_ && !again)
                fault();
            driver_.leave_native();
        }
        return again;
    }
    bool left(std::uint32_t graph, std::uint32_t child, std::uint64_t opened, bool again) override {
        return driver_.native_left(graph, child, opened, again);
    }
    bool never_ends(std::uint32_t graph) override { return driver_.native_never_ends(graph); }

    Driver& driver_;
    const Instance& script_;
    const native::Code& code_;
    const std::uint64_t leave_every_;
    const bool by_fault_;
    std::uint64_t& places_;
};

// Lean code whose bodies get what a block opened from the call itself, as from a kernel, if by_kernels; the script the
// printed code is of runs by that, if there is some, and with stencils every script by what is stitched from them.
class Driver final : public reck2::vm::GraphDriver {
public:
    using GraphDriver::GraphDriver;

    bool by_kernels = false;
    const native::Code* code = nullptr;
    reck2::blocks::StencilCode* stencils = nullptr;
    std::uint64_t leave_every = 0;
    bool by_fault = false;
    std::uint64_t places = 0;
    reck2::lean::Ran ran;

    void prepare() override {
        driver().prepare([this](PrintedScript::Instance& script) {
            const reck2::lean::InLayout placement(*script.compiled);
            if (stencils) {
                std::size_t bytes = 0;
                if (!can_print(*script.compiled))
                    return false;
                const native::Function run = stencils->stitch(operations_of(*script.compiled, placement, *stencils, false), bytes);
                if (!run)
                    throw std::runtime_error("there is no room for more code");
                stitched_.push_back({{}, run, nullptr});
                script.native = std::make_unique<PrintedScript>(driver(), script, stitched_.back(), leave_every, by_fault, places);
                script.ran = &ran;
                return false;
            }
            const std::vector<std::uint32_t> key = key_of(*script.compiled, placement);
            // The first word is the printer's version, and the text in tests/data may be as old as it is still the same.
            if (!code || !std::ranges::equal(code->key.subspan(1), std::span(key).subspan(1)))
                return false;
            script.native = std::make_unique<PrintedScript>(driver(), script, *code, leave_every, by_fault, places);
            script.ran = &ran;
            return false;
        });
    }
    std::uint64_t printed() const { return ran.by[static_cast<std::size_t>(reck2::lean::Way::Native)]; }

    bool run_kernel(const Target& block, reck2::lean::KernelResult& result) override {
        if (!by_kernels)
            return false;
        const BehaviorId id = block.node->id;
        const std::uint32_t before = block.node->flags();
        call(block);
        if (block.node->id != id)
            return true;  // it deleted itself
        const std::uint32_t flags = block.node->flags();
        for (std::uint32_t i = 0; i < block.node->record->shape.outputs; ++i)
            if (std::uint32_t& port = block.node->record->outputs()[i]; std::exchange(port, 0) != 0)
                result.opened |= std::uint64_t{1} << i;
        result.again = (flags & bf::Active) != 0;
        if (((before ^ flags) & bf::WaitsForMessage) != 0)
            touched({}, {});  // no kernel does this silently
        return true;
    }

private:
    std::deque<native::Code> stitched_;
};

// What scripts are stitched from here, each time in new memory, without the sites; null: this system has no stencils.
const reck2::blocks::StencilSet* stencils_here = reck2::blocks::stencil_set();
std::unique_ptr<reck2::blocks::StencilCode> stencils() {
    const reck2::blocks::StencilSet* const all = stencils_here;
    if (!all)
        return nullptr;
    auto made = std::make_unique<reck2::blocks::StencilCode>(*all);
    if (const std::string wrong = made->open(nullptr); !wrong.empty())
        throw std::runtime_error(wrong);
    return made;
}

// One VM: a script with input "In", toy blocks whose kernels log their name.
struct World {
    Module m;
    Store store;
    reck2::value::TypeRegistry types;
    KernelRegistry kernels;
    Interpreter interp{m, store, types, kernels};
    reck2::reference::GraphInterpreter reference{interp};
    reck2::lean::Cache cache;
    std::optional<Driver> lean;  // the reference interpreter while there is none
    std::vector<std::string> log;
    std::function<void(int frame)> before_frame;
    int runs = 0;  // for kernels that act once
    PrototypeId toy = m.add_prototype(ToyGuid, 1);
    PrototypeId event = m.add_prototype({0x1f0b52bf, 0x4c3342dd}, 0x00020000);
    BehaviorId script;
    std::uint32_t next_host = 1;

    World() {
        script = m.add_graph({}, "Script");
        m.behavior_mut(script)->flags |= bf::Script;
        m.add_input(script, "In");
        interp.set_graph_executor(&reference);
    }
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    // A function block with one input and `outs` outputs, its kernel a host
    // function that logs the name and runs `body`.
    BehaviorId block(BehaviorId graph, const std::string& name, std::int32_t priority, int outs, Body body) {
        const BehaviorId b = m.add_block(graph, toy, name);
        m.behavior_mut(b)->priority = priority;
        m.add_input(b, "In");
        for (int i = 0; i < outs; ++i)
            m.add_output(b, "Out");
        const std::uint32_t host = next_host++;
        m.behavior_mut(b)->function = Kernel{{}, host};
        kernels.add_host(host, [this, name, body](BlockContext& c) {
            log.push_back(name);
            return body(c);
        });
        return b;
    }
    // Such a block of a kind that a body calls by its kernel (Streaming Event,
    // by a function its row lists). The kernel stays what it is.
    BehaviorId kernel_block(BehaviorId graph, const std::string& name, std::int32_t priority, int outs, Body body) {
        const BehaviorId b = block(graph, name, priority, outs, std::move(body));
        m.behavior_mut(b)->prototype = event;
        kernels.name_host(m.behavior(b)->function.host, "StreamingEventV1");
        return b;
    }
    // A sub-graph with one input and one output.
    BehaviorId graph(BehaviorId parent, const std::string& name) {
        const BehaviorId g = m.add_graph(parent, name);
        m.add_input(g, "In");
        m.add_output(g, "Out");
        return g;
    }
    IoId in(BehaviorId b) const { return m.behavior(b)->inputs[0]; }
    IoId out(BehaviorId b) const { return m.behavior(b)->outputs[0]; }
    LinkId link(BehaviorId graph, IoId from, IoId to, std::int16_t delay = 0) {
        return m.add_link(graph, from, to, delay);
    }

    // Starts the script as a scene start does: activated with a reset.
    void start() {
        store.add_script(m, script);
        interp.activate(script, true, true);
    }

    // One frame: PreProcess, then the script's Execute.
    std::int32_t frame(int f) {
        if (before_frame) {
            before_frame(f);  // may edit the program
            store.sync(m);
        }
        if (lean && (lean->code || lean->stencils))
            lean->prepare();
        interp.begin_frame();
        return interp.execute(script);
    }
};

using Build = std::function<void(World&)>;

struct Ran : Counts {
    reck2::lean::Generic generic;
    reck2::lean::Calls calls;
    std::uint64_t stitched = 0;  // Executes of the script by stitched code
};

// Every script's state, as far as it is a result.
bool same_results(const World& a, const World& b) {
    const auto results = [](const World& w) {
        std::vector<std::vector<std::uint8_t>> values;
        for (std::uint32_t i = 0; i < w.m.entry_count(); ++i)
            if (const BehaviorId root = w.m.as_behavior(w.m.entry(i)); root && w.m.root_of(root) == root)
                for (const reck2::state::ItemRef& item : reck2::state::walk(w.m, root))
                    values.push_back(reck2::state::result_of(item.kind, reck2::state::item_value(w.m, w.store, item)));
        return values;
    };
    return results(a) == results(b);
}

// Gives the lean run's counts.
Ran compare(reck2::test::Suite& t, const Build& build, int frames) {
    World reference;
    World lean;
    World checked;
    World leaving;
    World leaving2;
    World owing;
    World kernels;
    const auto code = stencils();
    World stitched;
    World* const all[] = {&lean, &checked, &leaving, &leaving2, &owing, &kernels, &stitched};
    build(reference);
    reference.start();
    for (World* w : all) {
        build(*w);
        w->lean.emplace(w->m, w->interp, w->cache, reck2::lean::Options{.wide = w == &leaving2});
        w->start();
    }
    kernels.lean->by_kernels = true;
    stitched.lean->stencils = code.get();
    for (World* w : {&checked, &leaving, &leaving2, &kernels})
        w->lean->set_check(true);
    leaving.lean->set_leave_every(1);
    leaving2.lean->set_leave_every(2);
    for (int f = 0; f < frames; ++f) {
        const std::int32_t ret = reference.frame(f);
        for (World* w : all) {
            RECK2_CHECK(t, ret == w->frame(f));
            RECK2_CHECK(t, (w == &owing && f + 1 < frames) || same_results(reference, *w));
        }
    }
    for (World* w : all) {
        RECK2_CHECK(t, reference.log == w->log && !w->log.empty());
        RECK2_CHECK(t, (w == &stitched || reference.reference.executes() == w->lean->executes()) && w->reference.executes() == 0);  // it counts no child graphs
        RECK2_CHECK(t, w->lean->counts().disagreements == 0);
    }
    RECK2_CHECK(t, (kernels.lean->calls().kernels != 0) == (lean.lean->calls().without != 0));
    return {lean.lean->counts(), lean.lean->generic(), lean.lean->calls(), stitched.lean->printed()};
}

// Runs every frame it is active in, and fires its output.
std::int32_t poll(BlockContext& c) {
    c.activate_input(0, false);
    c.activate_output(0);
    return block_result::ActivateNextFrame;
}

// Kernels that now and then write, execute or edit what is not theirs, by numbers drawn from a seed: the same in every
// World with the same program.
struct Toy {
    World& w;
    std::mt19937 draw;
    bool put_back = false;  // most edits
    std::vector<BehaviorId> graphs{}, blocks{};
    std::vector<LinkId> links{};
    bool executing = false;

    std::size_t below(std::size_t n) { return draw() % n; }
    template <typename T>
    T pick(const std::vector<T>& list) {
        return list[below(list.size())];
    }
    void meddle() {
        const BehaviorId any = below(3) == 0 ? pick(graphs) : pick(blocks);
        const bool on = below(2) == 0;
        switch (below(9)) {
        case 0: w.store.set_io(w.in(any), on ? object_flags::IoActive : 0); break;
        case 1:
            if (!w.m.behavior(any)->outputs.empty())  // the script to print has none
                w.store.set_io(w.out(any), on ? object_flags::IoActive : 0);
            break;
        case 2: w.store.modify_flags(any, on ? bf::Active : 0, on ? 0 : bf::Active); break;
        case 3: w.store.modify_flags(any, on ? bf::WaitsForMessage : 0, on ? 0 : bf::WaitsForMessage); break;
        case 4: w.interp.activate(any, on, below(2) == 0); break;
        case 5: w.store.restore(Store(w.store)); break;
        case 6:
            if (!std::exchange(executing, true)) {
                w.interp.execute(any);
                executing = false;
            }
            break;
        case 7: {
            const std::int32_t was = w.m.behavior(any)->priority;
            set_priority(w.m, any, static_cast<std::int32_t>(below(4)));
            if (put_back && below(30) != 0)
                set_priority(w.m, any, was);
            break;
        }
        case 8: {
            const LinkId link = pick(links);
            const std::int16_t was = w.m.link(link)->initial_delay;
            set_link_delay(w.m, link, static_cast<std::int16_t>(below(4)));
            if (put_back && below(30) != 0)
                set_link_delay(w.m, link, was);
            break;
        }
        }
        w.store.sync(w.m);
    }
    std::int32_t kernel(BlockContext& c) {
        if (below(20) == 0)
            meddle();
        c.activate_input(0, below(20) == 0);
        c.activate_output(0, below(2) == 0);
        if (w.m.behavior(c.block())->outputs.size() > 1)
            c.activate_output(1, below(3) == 0);
        const bool waits = below(10) == 0;
        w.store.modify_flags(c.block(), waits ? bf::WaitsForMessage : 0, waits ? 0 : bf::WaitsForMessage);
        return below(3) == 0 ? block_result::ActivateNextFrame : block_result::Ok;
    }
};

// A program drawn from `seed`, the same in every World: graphs in graphs,
// delays, priorities, and those kernels.
// `more`: so many children more in the script's own graph.
void random_program(World& w, std::uint32_t seed, std::size_t more = 0) {
    const auto toy = std::make_shared<Toy>(Toy{w, std::mt19937(seed)});
    const auto below = [toy](std::size_t n) { return toy->below(n); };
    const auto pick = [toy](const auto& list) { return toy->pick(list); };
    const auto meddle = [toy] { toy->meddle(); };
    const auto kernel = [toy](BlockContext& c) { return toy->kernel(c); };
    w.interp.set_max_iterations(20);
    const std::function<void(BehaviorId, int)> fill = [&](BehaviorId g, int depth) {
        toy->graphs.push_back(g);
        w.m.add_input(g, "In2");
        std::vector<IoId> from = w.m.behavior(g)->inputs;
        std::vector<IoId> to = w.m.behavior(g)->outputs;
        const bool flat = below(2) == 0;
        for (std::size_t n = 2 + below(4) + (depth == 0 ? more : 0); n > 0; --n) {
            const std::int32_t priority = flat ? 0 : static_cast<std::int32_t>(below(3));
            const bool graph = depth < 2 && below(4) == 0;
            const auto block = below(2) == 0 ? &World::block : &World::kernel_block;
            const BehaviorId b =
                graph ? w.graph(g, "G") : (w.*block)(g, "B" + std::to_string(w.next_host), priority, 2, kernel);
            if (graph)
                fill(b, depth + 1);
            else
                toy->blocks.push_back(b);
            from.insert(from.end(), w.m.behavior(b)->outputs.begin(), w.m.behavior(b)->outputs.end());
            to.insert(to.end(), w.m.behavior(b)->inputs.begin(), w.m.behavior(b)->inputs.end());
        }
        for (std::size_t n = 2 * to.size(); n > 0; --n)
            toy->links.push_back(w.link(g, pick(from), pick(to), static_cast<std::int16_t>(below(2) * below(4))));
    };
    w.m.add_output(w.script, "Out");
    // One block that runs in every frame, so that something always does.
    w.link(w.script, w.in(w.script), w.in(w.block(w.script, "Clock", 0, 0, [meddle, below](BlockContext&) {
        if (below(6) == 0)
            meddle();
        return block_result::ActivateNextFrame;
    })));
    fill(w.script, 0);
}

// The script's graph as the compiler gets it.
reck2::lean::Source source(World& w, reck2::lean::Options options = {}) {
    w.store.sync(w.m);
    return reck2::own::read(w.m, w.store.nodes(), *w.store.nodes().find(w.script), {}, options).source;
}

// A layout that puts everything one after the other, and every block that may have a site into one.
struct Places final : reck2::lean::Placement {
    std::uint32_t base = 0;
    reck2::lean::SiteShape shape;

    std::uint32_t graph(std::uint32_t p) const override { return base + 32 * p; }
    std::uint32_t queue(std::uint32_t p) const override { return base + 1000 + 96 * p; }
    std::uint32_t port(std::uint32_t io) const override { return base + 2000 + 4 * io; }
    std::uint32_t countdown(std::uint32_t link) const override { return base + 3000 + 4 * link; }
    const reck2::lean::SiteShape* site(std::uint32_t) const override { return &shape; }
};

// A script to print: A, then a child graph with B, whose second output is a link with a delay of 1 to C. Gives that link.
// `toy`: its blocks do that instead.
LinkId script_to_print(World& w, const std::shared_ptr<Toy>& toy = nullptr) {
    const auto kernel = [&toy](Body own) { return toy ? [toy](BlockContext& c) { return toy->kernel(c); } : std::move(own); };
    const BehaviorId a = w.block(w.script, "A", 0, 1, kernel(poll));
    const BehaviorId sub = w.graph(w.script, "Sub");
    // Its second output every other time, and then it runs on by itself.
    const BehaviorId b = w.block(sub, "B", 0, 2, kernel([&w](BlockContext& c) {
        const std::int32_t more = ++w.runs % 2;
        c.activate_input(0, false);
        c.activate_output(0);
        if (more)
            c.activate_output(1);
        return more ? block_result::ActivateNextFrame : block_result::Ok;
    }));
    const BehaviorId c = w.block(sub, "C", 1, 1, kernel(pass));
    const std::vector<LinkId> links = {w.link(w.script, w.in(w.script), w.in(a)), w.link(w.script, w.out(a), w.in(sub)),
                                       w.link(sub, w.in(sub), w.in(b)), w.link(sub, w.out(b), w.out(sub), 2),
                                       w.link(sub, w.m.behavior(b)->outputs[1], w.in(c), 1)};
    if (toy) {
        toy->graphs = {w.script, sub};
        toy->blocks = {a, b, c};
        toy->links = links;
    }
    return links.back();
}

struct Printed {
    reck2::lean::Compiled script;
    Places places;

    // `site`: B is a Binary Switch, and its shape has a value of each kind of place.
    explicit Printed(bool site) : script(graph(site)) {
        if (site) {
            using Where = reck2::lean::Place::Where;
            places.shape.in = {{{Where::State, 4000, 4}, {}, 0, false, {}}, {{Where::NoSource, 0, 0}, {}, 0, false, {}}};
            places.shape.out = {{{Where::Ref, 0, 4}, {}, 0, false, {{Where::State, 4004, 4}}}};
            places.shape.local = {{{}, {}, 0, false, {}}};
            places.shape.ports = {places.port(5)};
        }
    }
    static reck2::lean::Source graph(bool site) {
        World w;
        script_to_print(w);
        reck2::lean::Source from = source(w);
        const auto kind = std::ranges::find(reck2::lean::block_table(), std::string_view("Binary Switch"), &reck2::lean::BlockRow::name);
        for (reck2::lean::Source::Behavior& s : from.behaviors)
            if (site && s.outputs.size() == 2)
                s.function = {kind->guid, kind->version, "", 0};
        return from;
    }
    std::string text(const std::string& name) const { return print_cpp(name, script, places); }
};

// The text is that of the file, but for the key, whose first word is the printer's own version, and the digits made of it.
// What it is instead is written beside the test, to be looked at and copied.
void as_expected(reck2::test::Suite& t, std::string text, const std::string& file) {
    constexpr std::string_view Symbol = "reck2_code_";
    for (std::size_t at = text.find(Symbol); at != std::string::npos; at = text.find(Symbol, at + 1))
        text.replace(at + Symbol.size(), 16, "tested");
    const auto without_key = [](std::string s) {
        const std::size_t at = s.find("Key[] = {");
        return at == std::string::npos ? s : s.erase(at, s.find("};", at) - at);
    };
    std::ifstream in(std::string(RECK2_TEST_DATA "/") + file);
    const std::string expected{std::istreambuf_iterator<char>(in), {}};
    const bool same = !text.empty() && without_key(text) == without_key(expected);
    if (!same)
        std::ofstream(file) << text;
    RECK2_CHECK(t, same);
}

}  // namespace

// Of tests/data/printed_graph.cpp, which is compiled into this program.
extern const native::Code reck2_code_tested;

namespace {

// Random programs on stitched code beside the reference interpreter: some at a loop limit that they reach, all with somebody
// who gives the links with a delay of 1 another turn. `more`: see random_program.
void random_stitched(reck2::test::Suite& t, std::size_t more) {
    std::uint64_t ran = 0;
    for (std::uint32_t seed = 0; seed < 200; ++seed) {
        const auto code = stencils();
        World reference;
        World stitched;
        for (World* w : {&reference, &stitched}) {
            random_program(*w, seed, more);
            if (seed % 4 == 0)
                w->interp.set_max_iterations(2);
            w->before_frame = [w](int f) {
                for (std::uint32_t i = 0; f % 3 == 2 && i < w->m.entry_count(); ++i)
                    if (const LinkId l = w->m.as_link(w->m.entry(i)); l && w->m.link(l)->initial_delay == 1)
                        if (auto* const node = w->store.nodes().find(l); node && node->down)
                            node->down->left = 2;
            };
        }
        stitched.lean.emplace(stitched.m, stitched.interp, stitched.cache);
        stitched.lean->stencils = code.get();
        for (World* w : {&reference, &stitched})
            w->start();
        for (int f = 0; f < 10; ++f)
            if (!RECK2_CHECK(t, reference.frame(f) == stitched.frame(f) && same_results(reference, stitched) && reference.log == stitched.log))
                return;
        ran += stitched.lean->printed();
    }
    RECK2_CHECK(t, !stencils_here || ran > 500);
}
void small_stitched(reck2::test::Suite& t) { random_stitched(t, 0); }
// The script's own graph has more children, delays or both than 32-bit registers have bits, or just not.
void large_stitched(reck2::test::Suite& t) { random_stitched(t, 28); }

// What may be done with the memory there: "r-x" and the like, "" where this test cannot ask.
std::string allowed(const void* at) {
#if defined(_MSC_VER)
    MEMORY_BASIC_INFORMATION info{};
    if (VirtualQuery(at, &info, sizeof info) == 0 || info.State != MEM_COMMIT)
        return "---";
    switch (info.Protect) {
    case PAGE_READWRITE: return "rw-";
    case PAGE_EXECUTE_READ: return "r-x";
    default: return std::format("{:x}", info.Protect);
    }
#elif defined(__linux__)
    std::ifstream maps("/proc/self/maps");
    for (std::string line; std::getline(maps, line);) {
        std::uintptr_t first = 0, end = 0;
        char can[5]{};
        if (std::sscanf(line.c_str(), "%zx-%zx %4s", &first, &end, can) == 3 && first <= reinterpret_cast<std::uintptr_t>(at) &&
            reinterpret_cast<std::uintptr_t>(at) < end)
            return std::string(can, 3);
    }
    return "---";
#else
    (void)at;
    return "";
#endif
}

// Memory for code is written or run, never both; pages that are run stay as they are when more are taken.
void written_then_run(reck2::test::Suite& t) {
    reck2::blocks::CodeMemory memory;
    std::byte* const first = memory.take(100);
    if (!first || allowed(first).empty())
        return;
    RECK2_CHECK(t, allowed(first) == "rw-");
    RECK2_CHECK(t, memory.seal(first, 100));
    std::byte* const second = memory.take(5000);
    RECK2_CHECK(t, second >= first + 100 && allowed(first) == "r-x" && allowed(second) == "rw-");
    RECK2_CHECK(t, memory.seal(second, 5000) && allowed(second) == "r-x" && allowed(second + 4999) == "r-x");
    RECK2_CHECK(t, memory.take(std::size_t{1} << 30) == nullptr);
    RECK2_CHECK(t, memory.take(SIZE_MAX) == nullptr);  // rounding up must not wrap to zero
}

// lean_test wrong-hole STENCIL N: whether these tests notice that hole N of that stencil is filled with what is 4 more, or with
// a number in the place of a bit. Status 1: they do not.
int with_a_wrong_hole(const std::string& stencil, std::size_t n) {
    using Hole = reck2::blocks::StencilHole;
    if (!stencils_here)
        return 0;
    reck2::blocks::StencilSet set = *stencils_here;
    std::vector<Hole> holes(set.holes.begin(), set.holes.end());
    const auto row = std::ranges::find(set.rows, stencil, [](const auto& r) { return std::string(r.name); });
    // Where each hole begins: on arm64 what goes into two instructions is one hole here.
    const auto second = [](const Hole& h) { return h.how == Hole::How::Second16 || h.how == Hole::How::Low12; };
    std::vector<std::size_t> begins;
    if (row != set.rows.end())
        for (const auto& part : {row->first, row->cold})
            for (std::size_t i = part.holes; i < part.holes + part.count; ++i)
                if (!second(holes[i]))
                    begins.push_back(i);
    if (n >= begins.size()) {
        std::cerr << "there is no such hole\n";
        return 2;
    }
    std::size_t at = begins[n];
    do {
        Hole& hole = holes[at];
        if (hole.what == Hole::What::Bit)
            hole.what = Hole::What::Value;
        else
            hole.add += 4;
    } while (++at < holes.size() && second(holes[at]));
    set.holes = holes;
    stencils_here = &set;
    reck2::test::Suite suite;
    suite.run("with a wrong hole", stencil.starts_with("large_") || stencil.ends_with("_half") ? large_stitched : small_stitched);
    stencils_here = nullptr;
    return suite.finish() == 0 ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 4 && argv[1] == std::string("wrong-hole"))
        return with_a_wrong_hole(argv[2], std::stoul(argv[3]));
    reck2::test::Suite suite;

    suite.run("2.3 an output fires its links in its own list's order, not the graph's; LIFO among equals, "
              "priority first",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId a = w.block(w.script, "A", 0, 1, pass);
                          // B and C (priority 3) stack LIFO; D (5) goes above them.
                          const BehaviorId b = w.block(w.script, "B", 3, 0, pass);
                          const BehaviorId cc = w.block(w.script, "C", 3, 0, pass);
                          const BehaviorId d = w.block(w.script, "D", 5, 0, pass);
                          w.link(w.script, w.in(w.script), w.in(a));
                          const LinkId ab = w.link(w.script, w.out(a), w.in(b));
                          const LinkId ac = w.link(w.script, w.out(a), w.in(cc));
                          w.link(w.script, w.out(a), w.in(d));
                          // The graph lists A->C before A->B; A.out lists A->B first.
                          std::vector<LinkId>& links = w.m.behavior_mut(w.script)->links;
                          std::iter_swap(std::find(links.begin(), links.end(), ab),
                                         std::find(links.begin(), links.end(), ac));
                      },
                      1);
                  RECK2_CHECK(t, c.on_the_spot == 1 && c.stops == 0);
              });

    suite.run("2.3 a block runs twice in one frame; a link onto the graph's own input queues nothing",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId x = w.block(w.script, "X", 0, 1, pass);
                          const BehaviorId y = w.block(w.script, "Y", 0, 1, [&w](BlockContext& ctx) {
                              ctx.activate_input(0, false);
                              if (++w.runs == 1)
                                  ctx.activate_output(0);
                              return block_result::Ok;
                          });
                          w.link(w.script, w.in(w.script), w.in(x));
                          w.link(w.script, w.out(x), w.in(y));
                          w.link(w.script, w.out(y), w.in(x));
                          w.link(w.script, w.out(y), w.in(w.script));
                      },
                      1);
                  RECK2_CHECK(t, c.stops == 0);
              });

    suite.run("2.4 loop limit: the break, CKBR_INFINITELOOP, the left-over stack and RESERVED0 into the next frames",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId x = w.block(w.script, "X", 0, 1, pass);
                          const BehaviorId y = w.block(w.script, "Y", 0, 1, pass);
                          w.link(w.script, w.in(w.script), w.in(x));
                          w.link(w.script, w.out(x), w.in(y));
                          w.link(w.script, w.out(y), w.in(x));
                          w.interp.set_max_iterations(3);
                      },
                      3);
                  RECK2_CHECK(t, c.stops == 0);
              });

    suite.run("2.6 delays: a countdown of 3 in flight across frames, a trigger in flight is swallowed; 2.5 a "
              "child waiting for a message keeps the graph active",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId a = w.block(w.script, "A", 0, 1, [&w](BlockContext& ctx) {
                              ctx.activate_output(0);
                              return ++w.runs < 3 ? block_result::ActivateNextFrame : block_result::Ok;
                          });
                          const BehaviorId b = w.block(w.script, "B", 0, 0, pass);
                          w.link(w.script, w.in(w.script), w.in(a));
                          w.link(w.script, w.out(a), w.in(b), 3);
                          // B ran in frame 3; from frame 4 only its bit keeps the graph ACTIVE.
                          w.before_frame = [&w, b](int f) {
                              if (f == 4)
                                  w.store.modify_flags(b, bf::WaitsForMessage, 0);
                          };
                      },
                      6);
                  RECK2_CHECK(t, c.stops == 0);
              });

    suite.run("2.5 a delayed link onto the graph's own output: the graph goes active, its parent sees the output "
              "in the same frame",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId s = w.graph(w.script, "S");
                          const BehaviorId u = w.block(s, "U", 0, 1, pass);
                          w.link(s, w.in(s), w.in(u));
                          w.link(s, w.out(u), w.out(s), 1);
                          const BehaviorId tt = w.block(w.script, "T", 0, 0, pass);
                          w.link(w.script, w.in(w.script), w.in(s));
                          w.link(w.script, w.out(s), w.in(tt));
                      },
                      2);
                  RECK2_CHECK(t, c.stops == 0);
              });

    suite.run("2.7 a block without a function keeps itself and its graph active", [](reck2::test::Suite& t) {
        const Counts c = compare(
            t,
            [](World& w) {
                const BehaviorId a = w.block(w.script, "A", 0, 0, pass);
                const BehaviorId n = w.block(w.script, "N", 0, 0, pass);
                w.m.behavior_mut(n)->function = Kernel{{}, 999};  // nothing registered
                w.link(w.script, w.in(w.script), w.in(a));
                w.link(w.script, w.in(w.script), w.in(n));
            },
            2);
        RECK2_CHECK(t, c.stops == 0);
    });

    suite.run("2.1 a kernel executes its own graph again: the inner Execute rebuilds the shared stack",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId a = w.block(w.script, "A", 0, 1, [&w](BlockContext& ctx) {
                              if (++w.runs == 1)
                                  ctx.interpreter().execute(w.script);
                              return pass(ctx);
                          });
                          const BehaviorId b = w.block(w.script, "B", 0, 1, pass);
                          const BehaviorId cc = w.block(w.script, "C", 0, 0, pass);
                          w.link(w.script, w.in(w.script), w.in(a));
                          w.link(w.script, w.in(w.script), w.in(b));
                          w.link(w.script, w.out(a), w.in(b));
                          w.link(w.script, w.out(b), w.in(cc));
                      },
                      1);
                  RECK2_CHECK(t, c.stops == 0);
              });

    suite.run("a kernel edits its own graph: the Execute goes on in new code at the same place",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          // K delays its output's first link, to B, so B must not run
                          // now, which the code made before the edit would not know.
                          // C and D then ping-pong into the loop limit, reached in
                          // time only if K's pop is still counted.
                          const BehaviorId b = w.block(w.script, "B", 0, 0, pass);
                          const BehaviorId cc = w.block(w.script, "C", 0, 1, pass);
                          const BehaviorId d = w.block(w.script, "D", 0, 1, pass);
                          const BehaviorId k = w.block(w.script, "K", 0, 1, [&w](BlockContext& ctx) {
                              if (++w.runs == 1) {
                                  set_link_delay(w.m, w.m.io(ctx.output(0))->links[0], 2);
                                  w.store.sync(w.m);
                              }
                              return pass(ctx);
                          });
                          w.link(w.script, w.in(w.script), w.in(k));
                          w.link(w.script, w.out(k), w.in(b));
                          w.link(w.script, w.out(k), w.in(cc));
                          w.link(w.script, w.out(cc), w.in(d));
                          w.link(w.script, w.out(d), w.in(cc));
                          w.interp.set_max_iterations(3);
                      },
                      2);
                  RECK2_CHECK(t, c.stops == 1 && c.taken_out == 1 && c.on_the_spot == 1);
              });

    suite.run("a layout has every record of a script once, in the order they run, and depends on the port counts",
              [](reck2::test::Suite& t) {
                  const auto layout = [](int outs) {
                      World w;
                      const BehaviorId late = w.block(w.script, "Late", 0, 0, pass);
                      const BehaviorId a = w.block(w.script, "A", 0, outs, pass);
                      const BehaviorId s = w.graph(w.script, "S");
                      const BehaviorId b = w.block(s, "B", 0, 1, pass);
                      w.link(w.script, w.in(w.script), w.in(a));
                      w.link(w.script, w.out(a), w.in(s));
                      w.link(s, w.in(s), w.in(b));
                      w.link(w.script, w.out(s), w.in(late), 2);
                      w.lean.emplace(w.m, w.interp, w.cache);
                      w.start();
                      w.interp.begin_frame();
                      w.lean->prepare();
                      std::vector<std::ptrdiff_t> at;
                      const auto* const first = reinterpret_cast<const std::byte*>(w.store.nodes().node(w.script));
                      for (const BehaviorId id : {w.script, a, s, b, late})
                          at.push_back(reinterpret_cast<const std::byte*>(w.store.nodes().node(id)) - first);
                      return at;
                  };
                  const std::vector<std::ptrdiff_t> one = layout(1);
                  const std::vector<std::ptrdiff_t> two = layout(2);
                  RECK2_CHECK(t, std::is_sorted(one.begin(), one.end()) && one.back() < 256);
                  RECK2_CHECK(t, two[1] == one[1] && two[2] == one[2] + 8);  // whole 64-bit words
              });

    suite.run("a script made and run in one phase, and one edited in its Execute, run loose and are packed before the "
              "next phase",
              [](reck2::test::Suite& t) {
                  World w;
                  const BehaviorId more = w.block({}, "More", 0, 0, pass);
                  BehaviorId k;
                  k = w.block(w.script, "K", 0, 1, [&](BlockContext& c) {
                      if (++w.runs == 2) {
                          add_sub_behavior(w.m, w.script, more);
                          w.link(w.script, w.out(k), w.in(more));
                          w.store.sync(w.m);
                      }
                      c.activate_output(0);
                      return block_result::ActivateNextFrame;
                  });
                  w.link(w.script, w.in(w.script), w.in(k));
                  w.lean.emplace(w.m, w.interp, w.cache);
                  w.start();
                  const auto packed = [&] {
                      return w.store.nodes().find(w.script)->memory == w.store.nodes().find(k)->memory;
                  };
                  RECK2_CHECK(t, w.interp.execute(w.script) == block_result::Ok && !packed());  // no phase began
                  w.lean->prepare();
                  RECK2_CHECK(t, packed());
                  w.interp.execute(w.script);
                  RECK2_CHECK(t, !packed() && w.log == std::vector<std::string>({"K", "K", "More"}));
                  w.lean->prepare();
                  RECK2_CHECK(t, packed() && w.store.nodes().find(more)->memory == w.store.nodes().find(k)->memory);
              });

    suite.run("a kernel edits a sibling sub-graph and executes it: new code runs that sub-graph, then the "
              "parent goes on",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId s = w.graph(w.script, "S");
                          const BehaviorId u = w.block(s, "U", 0, 0, pass);
                          const LinkId su = w.link(s, w.in(s), w.in(u));
                          // K delays S's inner link, then runs S with its input on:
                          // U must not run now.
                          const BehaviorId k = w.block(w.script, "K", 0, 0, [&w, s, su](BlockContext& ctx) {
                              if (++w.runs == 1) {
                                  set_link_delay(w.m, su, 2);
                                  w.store.sync(w.m);
                                  ctx.interpreter().store().set_io(w.in(s), object_flags::IoActive);
                                  ctx.interpreter().execute(s);
                              }
                              return pass(ctx);
                          });
                          w.link(w.script, w.in(w.script), w.in(k));
                      },
                      3);
                  RECK2_CHECK(t, c.on_the_spot == 2 && c.stops == 1);
              });

    // As CK2 does with an access violation: the kernel around it catches it.
    suite.run("an Execute inside a kernel breaks off and the kernel goes on: so does the graph around it",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId s = w.graph(w.script, "S");
                          const BehaviorId u = w.block(s, "U", 0, 0, [](BlockContext&) -> std::int32_t { throw 0; });
                          w.link(s, w.in(s), w.in(u));
                          const BehaviorId k = w.block(w.script, "K", 0, 1, [&w, s](BlockContext& ctx) {
                              ctx.interpreter().store().set_io(w.in(s), object_flags::IoActive);
                              try {
                                  ctx.interpreter().execute(s);
                              } catch (int) {
                              }
                              return pass(ctx);
                          });
                          const BehaviorId b = w.block(w.script, "B", 0, 0, pass);
                          w.link(w.script, w.in(w.script), w.in(k));
                          w.link(w.script, w.out(k), w.in(b));
                      },
                      1);
                  RECK2_CHECK(t, c.stops == 0);
              });

    suite.run("a block RemoveSubBehavior took out is still a link's end: it runs, and the graph's code follows its "
              "priority",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId a = w.block(w.script, "A", 0, 1, [](BlockContext& ctx) {
                              ctx.activate_output(0);
                              return block_result::ActivateNextFrame;
                          });
                          const BehaviorId x = w.block(w.script, "X", 0, 0, pass);
                          const BehaviorId y = w.block(w.script, "Y", 5, 0, pass);
                          w.link(w.script, w.in(w.script), w.in(a));
                          w.link(w.script, w.out(a), w.in(y));
                          w.link(w.script, w.out(a), w.in(x));
                          remove_sub_behavior(w.m, w.script, x);
                          // X is a root of its own now; it goes above Y, which code
                          // keeping X's old priority would not do.
                          w.before_frame = [&w, x](int f) {
                              if (f == 1)
                                  set_priority(w.m, x, 10);
                          };
                      },
                      2);
                  RECK2_CHECK(t, c.on_the_spot == 2 && c.taken_out == 1 && c.stops == 0);
              });

    suite.run("a link RemoveSubBehaviorLink left in its start's list still fires", [](reck2::test::Suite& t) {
        const Counts c = compare(
            t,
            [](World& w) {
                const BehaviorId a = w.block(w.script, "A", 0, 1, pass);
                const BehaviorId b = w.block(w.script, "B", 0, 0, pass);
                w.link(w.script, w.in(w.script), w.in(a));
                const LinkId ab = w.link(w.script, w.out(a), w.in(b));
                reck2::state::remove_sub_behavior_link(w.m, w.store, w.script, ab);
            },
            1);
        RECK2_CHECK(t, c.stops == 0);
    });

    suite.run("a link of the parent graph ends inside a sub-graph: the parent queues and runs the inner block",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId s = w.graph(w.script, "S");
                          const BehaviorId u = w.block(s, "U", 0, 0, pass);
                          const BehaviorId a = w.block(w.script, "A", 0, 1, pass);
                          w.link(w.script, w.in(w.script), w.in(a));
                          w.link(w.script, w.out(a), w.in(u));
                      },
                      1);
                  RECK2_CHECK(t, c.stops == 0);
              });

    suite.run("a block in two children lists of one root (AddSubBehavior leaves the old list) runs from both",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId g1 = w.graph(w.script, "G1");
                          const BehaviorId g2 = w.graph(w.script, "G2");
                          const BehaviorId x = w.block(g1, "X", 0, 0, pass);
                          add_sub_behavior(w.m, g2, x);
                          w.link(w.script, w.in(w.script), w.in(g1));
                          w.link(w.script, w.in(w.script), w.in(g2));
                          w.link(g1, w.in(g1), w.in(x));
                          w.link(g2, w.in(g2), w.in(x));
                      },
                      1);
                  RECK2_CHECK(t, c.stops == 0);
              });

    suite.run("a kernel destroys a block that is on the stack, and a new block takes its record: the Execute goes on "
              "without either",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          // A fires every frame and queues B, then K above it.
                          // In frame 2 K destroys B, queued below it, and adds N.
                          const BehaviorId a = w.block(w.script, "A", 0, 1, [](BlockContext& ctx) {
                              ctx.activate_input(0, false);
                              ctx.activate_output(0);
                              return block_result::ActivateNextFrame;
                          });
                          const BehaviorId b = w.block(w.script, "B", 0, 0, pass);
                          const BehaviorId k = w.block(w.script, "K", 0, 0, [&w, b](BlockContext& ctx) {
                              if (++w.runs == 3) {
                                  const Ref gone[] = {b, w.in(b)};
                                  destroy(w.m, gone, true);
                                  w.store.sync(w.m);
                                  w.block(w.script, "N", 0, 0, pass);
                                  w.store.sync(w.m);
                              }
                              return pass(ctx);
                          });
                          w.link(w.script, w.in(w.script), w.in(a));
                          w.link(w.script, w.out(a), w.in(b));
                          w.link(w.script, w.out(a), w.in(k));
                      },
                      5);
                  // On the way, B's place on the stack is popped and counted.
                  RECK2_CHECK(t, c.stops == 2 && c.taken_out >= 1);
              });

    suite.run("a kernel destroys the sub-graph it runs in, and later the script itself: each Execute ends there",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const auto kill = [&w](BehaviorId g) {
                              const Ref gone[] = {g};
                              destroy(w.m, gone, true);
                              w.store.sync(w.m);
                          };
                          const BehaviorId s = w.graph(w.script, "S");
                          const BehaviorId k = w.block(s, "K", 0, 0, [kill, s](BlockContext&) {
                              kill(s);
                              return block_result::Ok;
                          });
                          const BehaviorId a = w.block(w.script, "A", 0, 0, [&w, kill](BlockContext&) {
                              if (++w.runs == 2)
                                  kill(w.script);
                              return block_result::ActivateNextFrame;
                          });
                          w.link(w.script, w.in(w.script), w.in(s));
                          w.link(w.script, w.in(w.script), w.in(a));
                          w.link(s, w.in(s), w.in(k));
                      },
                      3);
                  RECK2_CHECK(t, c.stops == 3);
              });

    suite.run("a sub-graph's link from its output to its input is in the output's list, which the parent walks too",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          // U fires G's output every other run: G runs twice
                          // in a frame, and the second scan clears the bit
                          // the parent set after the first.
                          const BehaviorId g = w.graph(w.script, "G");
                          const BehaviorId u = w.block(g, "U", 0, 1, [&w](BlockContext& ctx) {
                              ctx.activate_input(0, false);
                              if (++w.runs % 2 != 0)
                                  ctx.activate_output(0);
                              return block_result::Ok;
                          });
                          w.link(g, w.in(g), w.in(u));
                          w.link(g, w.out(u), w.out(g));
                          w.link(g, w.out(g), w.in(g));
                          w.link(w.script, w.in(w.script), w.in(g));
                          w.before_frame = [&w](int) { w.store.set_io(w.in(w.script), object_flags::IoActive); };
                      },
                      4);
                  RECK2_CHECK(t, c.stops == 0);
              });

    suite.run("a delayed link moved from a sub-graph to its parent while it counts down waits no longer",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          // U polls and fires once. In frame 2 its link goes
                          // to the script, from X to Y: nobody starts Y.
                          const BehaviorId s = w.graph(w.script, "S");
                          const BehaviorId u = w.block(s, "U", 0, 1, [&w](BlockContext& ctx) {
                              ctx.activate_input(0, false);
                              if (++w.runs == 1)
                                  ctx.activate_output(0);
                              return block_result::ActivateNextFrame;
                          });
                          const BehaviorId x = w.block(w.script, "X", 0, 1, pass);
                          const BehaviorId y = w.block(w.script, "Y", 0, 0, pass);
                          w.link(s, w.in(s), w.in(u));
                          const LinkId l = w.link(s, w.out(u), w.out(s), 6);
                          w.link(w.script, w.in(w.script), w.in(s));
                          w.before_frame = [&w, s, l, x, y](int f) {
                              if (f != 2)
                                  return;
                              reck2::state::remove_sub_behavior_link(w.m, w.store, s, l);
                              set_link_start(w.m, l, w.out(x));
                              set_link_end(w.m, l, w.in(y));
                              reck2::state::add_sub_behavior_link(w.m, w.store, w.script, l);
                          };
                      },
                      8);
                  RECK2_CHECK(t, c.on_the_spot == 2 && c.stops == 0);
              });

    suite.run("a kernel in a sub-graph edits the script above it: the sub-graph and then the script go on in new "
              "code; a block taken out of the script while it is on the stack still runs",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId s = w.graph(w.script, "S");
                          const BehaviorId a = w.block(w.script, "A", 0, 1, pass);
                          const BehaviorId queued = w.block(w.script, "Queued", -1, 1, pass);
                          const BehaviorId after = w.block(w.script, "After", 0, 0, pass);
                          const LinkId to_after = w.link(w.script, w.out(s), w.in(after));
                          const BehaviorId k = w.block(s, "K", 0, 1, [&w, s, queued, to_after](BlockContext& ctx) {
                              if (++w.runs == 1) {
                                  remove_sub_behavior(w.m, w.script, queued);
                                  set_link_delay(w.m, to_after, 1);
                                  set_priority(w.m, s, 1);
                                  w.store.sync(w.m);
                                  w.interp.activate(w.script, true, false);  // an activation after it changes nothing
                              }
                              return pass(ctx);
                          });
                          w.link(s, w.in(s), w.in(k));
                          w.link(s, w.out(k), w.out(s));
                          w.link(w.script, w.in(w.script), w.in(a));
                          w.link(w.script, w.out(a), w.in(queued));
                          w.link(w.script, w.out(a), w.in(s));
                      },
                      3);
                  RECK2_CHECK(t, c.stops == 2 && c.taken_out == 1);
              });

    suite.run("the loop limit is the one the Execute began with", [](reck2::test::Suite& t) {
        compare(
            t,
            [](World& w) {
                const BehaviorId x = w.block(w.script, "X", 0, 1, [&w](BlockContext& ctx) {
                    ctx.interpreter().set_max_iterations(++w.runs + 1);
                    return pass(ctx);
                });
                w.link(w.script, w.in(w.script), w.in(x));
                w.link(w.script, w.out(x), w.in(x));
                w.interp.set_max_iterations(5);
            },
            3);
    });

    // A fires B and then C, which its output lists in that order.
    const auto small = [](World& w) {
        const BehaviorId a = w.block(w.script, "A", 0, 1, pass);
        const BehaviorId b = w.block(w.script, "B", 0, 0, pass);
        const BehaviorId cc = w.block(w.script, "C", 0, 0, pass);
        w.link(w.script, w.in(w.script), w.in(a));
        w.link(w.script, w.out(a), w.in(b));
        w.link(w.script, w.out(a), w.in(cc));
        return a;
    };

    suite.run("the same input compiles to the same code, without an instance; two scripts share it and keep their "
              "own state",
              [&small](reck2::test::Suite& t) {
                  World w;
                  small(w);
                  const reck2::lean::Source from = source(w);
                  const reck2::lean::Code code = reck2::lean::compile(from);
                  RECK2_CHECK(t, code == reck2::lean::compile(from) && !code.code.empty());

                  World other;  // its entries have other numbers
                  other.block(other.script, "Gone", 0, 0, pass);
                  const Ref gone[] = {other.m.behavior(other.script)->children[0]};
                  destroy(other.m, gone, true);
                  other.next_host = 1;
                  small(other);
                  RECK2_CHECK(t, source(other) == from);
                  reck2::lean::Cache cache;
                  for (World* x : {&w, &other}) {
                      x->lean.emplace(x->m, x->interp, cache);
                      x->start();
                  }
                  w.frame(0);
                  RECK2_CHECK(t, cache.compiles() == 1 && w.log == std::vector<std::string>({"A", "C", "B"}));
                  RECK2_CHECK(t, other.log.empty() && (other.store.behavior(other.script)->flags() & bf::Active) != 0);
                  other.frame(0);
                  RECK2_CHECK(t, cache.compiles() == 1 && cache.hits() == 1 && other.log == w.log);
                  w.lean.reset();  // before the cache
                  other.lean.reset();
              });

    suite.run("a kept code is found by the whole key: each input changed alone compiles anew, changed back it is found",
              [&small](reck2::test::Suite& t) {
                  World w;
                  const BehaviorId a = small(w);
                  reck2::lean::Cache cache;
                  cache.get(source(w));
                  const auto missed_once = [&](const auto& change, const auto& back) {
                      const std::uint64_t before = cache.compiles();
                      change();
                      cache.get(source(w));
                      const bool missed = cache.compiles() == before + 1;
                      back();
                      cache.get(source(w));
                      return missed && cache.compiles() == before + 1;
                  };
                  const LinkId ab = w.m.io(w.out(a))->links[0];
                  RECK2_CHECK(t, missed_once([&] { set_link_delay(w.m, ab, 1); }, [&] { set_link_delay(w.m, ab, 0); }));
                  const Kernel own = w.m.behavior(a)->function;
                  RECK2_CHECK(t, missed_once([&] { w.m.behavior_mut(a)->function = Kernel{w.toy, 0}; },
                                             [&] { w.m.behavior_mut(a)->function = own; }));
                  const auto swap_links = [&] { std::swap(w.m.io_mut(w.out(a))->links[0], w.m.io_mut(w.out(a))->links[1]); };
                  RECK2_CHECK(t, missed_once(swap_links, swap_links));
                  const std::uint64_t before = cache.compiles();
                  cache.get(source(w, {.generic_only = true}));
                  RECK2_CHECK(t, cache.compiles() == before + 1);
              });

    suite.run("a sub-graph with an instance of its own is shared; not without bodies, which keep nothing",
              [](reck2::test::Suite& t) {
                  for (const bool generic_only : {false, true}) {
                      World w;
                      const BehaviorId s = w.graph(w.script, "S");
                      w.link(w.script, w.in(w.script), w.in(s));
                      w.link(s, w.in(s), w.in(w.block(s, "U", 0, 0, pass)));
                      w.lean.emplace(w.m, w.interp, w.cache, reck2::lean::Options{.generic_only = generic_only});
                      w.start();
                      w.frame(0);
                      w.interp.execute(s);
                      RECK2_CHECK(t, w.lean->instance(s)->shared == !generic_only);
                      RECK2_CHECK(t, !w.lean->instance(w.script)->shared);
                  }
              });

    suite.run("prepared scripts run without a compilation; an edit between two frames makes one", [&small](reck2::test::Suite& t) {
        World w;
        const BehaviorId a = small(w);
        w.lean.emplace(w.m, w.interp, w.cache);
        w.start();
        BehaviorManager manager(w.interp);
        manager.begin_pass(0.0f);
        RECK2_CHECK(t, w.cache.compiles() == 1 && w.lean->counts().batch == 1);
        for (int f = 0; f < 5; ++f)
            w.frame(f);
        const Counts& c = w.lean->counts();
        RECK2_CHECK(t, c.executes == 5 && c.on_the_spot == 0 && c.stops == 0 && w.cache.compiles() == 1);
        // Two notices, the second of something the script does not use, which
        // does not bring its code back.
        set_priority(w.m, a, 7);
        w.store.sync(w.m);
        w.m.add_graph({}, "Far");
        w.store.sync(w.m);
        w.frame(5);
        RECK2_CHECK(t, c.taken_out == 1 && c.on_the_spot == 1 && w.cache.compiles() == 2);
        // The next one is made before the pass.
        set_priority(w.m, a, 8);
        w.store.sync(w.m);
        manager.begin_pass(0.0f);
        w.frame(6);
        RECK2_CHECK(t, c.batch == 2 && c.on_the_spot == 1 && w.cache.compiles() == 3);
    });

    suite.run("every program fact in the records, changed alone, takes the code out", [&small](reck2::test::Suite& t) {
        const auto swapped = [](auto& list) { std::swap(list.at(0), list.at(1)); };
        // Each keeps the others as they are; A is the script's child 0.
        const std::pair<const char*, std::function<void(World&, BehaviorId a)>> edits[] = {
            {"how it runs", [](World& w, BehaviorId) { w.m.behavior_mut(w.script)->flags |= bf::UseFunction; }},
            {"priority", [](World& w, BehaviorId a) { w.m.behavior_mut(a)->priority = 7; }},
            {"function", [](World& w, BehaviorId a) { w.m.behavior_mut(a)->function = Kernel{w.toy, 0}; }},
            {"outputs", [&](World& w, BehaviorId a) { swapped(w.m.behavior_mut(a)->outputs); }},
            {"a graph's links", [&](World& w, BehaviorId) { swapped(w.m.behavior_mut(w.script)->links); }},
            {"children", [&](World& w, BehaviorId) { swapped(w.m.behavior_mut(w.script)->children); }},
            {"IO direction", [](World& w, BehaviorId a) { w.m.io_mut(w.in(a))->object_flags ^= object_flags::IoTypeMask; }},
            {"IO owner", [](World& w, BehaviorId a) { w.m.io_mut(w.in(a))->owner = w.script; }},
            {"an IO's links", [&](World& w, BehaviorId a) { swapped(w.m.io_mut(w.out(a))->links); }},
            {"delay", [](World& w, BehaviorId a) { w.m.link_mut(w.m.io(w.out(a))->links[0])->initial_delay = 1; }},
            {"start", [](World& w, BehaviorId a) { w.m.link_mut(w.m.io(w.out(a))->links[0])->start = w.m.behavior(a)->outputs[1]; }},
            {"end", [](World& w, BehaviorId a) { w.m.link_mut(w.m.io(w.out(a))->links[0])->end = w.in(a); }},
        };
        for (const auto& [name, edit] : edits) {
            World w;
            const BehaviorId a = small(w);
            w.m.add_output(a, "Second");
            w.lean.emplace(w.m, w.interp, w.cache);
            w.lean->set_check(true);
            w.start();
            w.interp.prepare();
            edit(w, a);
            w.m.touch(w.script);
            w.store.sync(w.m);
            const bool told = w.lean->counts().taken_out == 1;
            w.frame(0);
            if (!RECK2_CHECK(t, told && w.lean->counts().disagreements == 0))
                std::printf("  %s: told %d, disagreements %d\n", name, told,
                            static_cast<int>(w.lean->counts().disagreements));
        }
    });

    suite.run("the check mode reports a change nobody notified", [&small](reck2::test::Suite& t) {
        World w;
        const BehaviorId a = small(w);
        w.lean.emplace(w.m, w.interp, w.cache);
        w.lean->set_check(true);
        w.start();
        w.frame(0);
        RECK2_CHECK(t, w.lean->counts().disagreements == 0);
        w.m.unwatch(*w.lean);
        set_priority(w.m, a, 8);
        w.store.sync(w.m);
        w.interp.activate(w.script, true, true);
        w.frame(1);
        RECK2_CHECK(t, w.lean->counts().disagreements > 0);
    });

    // Bodies (lean-code.md section 8).
    suite.run("a body runs from where the last one ended: one look, whichever children rest", [](reck2::test::Suite& t) {
        const Ran c = compare(
            t,
            [](World& w) {
                // Two loops of their own; each rests in some of the frames.
                const auto loop = [&w](const char* name, int period) {
                    const BehaviorId a = w.block(w.script, name, 0, 1, [n = 0, period](BlockContext& ctx) mutable {
                        ctx.activate_input(0, false);
                        if (++n % period == 0)
                            ctx.activate_output(0);
                        return n % period == 0 ? block_result::Ok : block_result::ActivateNextFrame;
                    });
                    w.link(w.script, w.in(w.script), w.in(a));
                    w.link(w.script, w.out(a), w.in(a), 1);
                };
                loop("A", 2);
                loop("B", 3);
            },
            9);
        RECK2_CHECK(t, c.generic.looks == 1 && c.generic.not_ready + c.generic.written_out == 0);
    });

    suite.run("a body calls a block nobody knows and goes on; one that is switched off behind its back is on when it is woken",
              [](reck2::test::Suite& t) {
                  World w;
                  const BehaviorId a = w.block(w.script, "A", 0, 1, poll);
                  const BehaviorId b = w.block(w.script, "B", 0, 0, [](BlockContext&) { return block_result::ActivateNextFrame; });
                  w.link(w.script, w.in(w.script), w.in(a));
                  w.link(w.script, w.out(a), w.in(b));
                  w.lean.emplace(w.m, w.interp, w.cache);
                  w.start();
                  w.frame(0);
                  w.store.behavior(b)->node->bits.set_active(false);
                  w.frame(1);
                  RECK2_CHECK(t, (w.store.behavior(b)->flags() & bf::Active) != 0 && (w.log == std::vector<std::string>{"A", "B", "A", "B"}));
                  const reck2::lean::Generic& g = w.lean->generic();
                  RECK2_CHECK(t, g.looks == 1 && g.not_ready + g.refused + g.called + g.written_out == 0);
              });

    suite.run("a block that writes a sibling's state: the body is written out, the generic code goes on, and the next "
              "Execute runs the body without a look",
              [](reck2::test::Suite& t) {
                  const Ran c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId a = w.block(w.script, "A", 0, 1, poll);
                          const BehaviorId b = w.block(w.script, "B", 0, 0, pass);
                          const BehaviorId far = w.block(w.script, "Far", 0, 0, pass);
                          const BehaviorId k = w.block(w.script, "K", 0, 1, [&w, far](BlockContext& ctx) {
                              if (++w.runs == 2)
                                  w.store.modify_flags(far, bf::Active, 0);
                              return pass(ctx);
                          });
                          w.link(w.script, w.in(w.script), w.in(a));
                          w.link(w.script, w.out(a), w.in(b));  // on the stack under K
                          w.link(w.script, w.out(a), w.in(k));
                          w.link(w.script, w.out(k), w.in(far), 1);  // fired after it was written out
                      },
                      4);
                  RECK2_CHECK(t, c.generic.written_out == 1 && c.generic.looks == 1);
              });

    suite.run("a kernel call: its outputs from the lowest up, whatever order they opened in, each with all its links; "
              "left open for the generic code when the body ends in it",
              [](reck2::test::Suite& t) {
                  const Ran c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId far = w.block(w.script, "Far", 0, 0, pass);
                          const BehaviorId a = w.kernel_block(w.script, "A", 0, 4, [&w, far](BlockContext& ctx) {
                              const bool again = poll(ctx) == block_result::ActivateNextFrame && ++w.runs != 4;
                              ctx.activate_output(3);
                              ctx.activate_output(1);
                              ctx.activate_output(0, w.runs % 2 == 0);
                              if (w.runs == 3)
                                  w.store.modify_flags(far, bf::Active, 0);
                              return again ? block_result::ActivateNextFrame : block_result::Ok;
                          });
                          const auto out = [&w, a](std::size_t n) { return w.m.behavior(a)->outputs[n]; };
                          const BehaviorId b = w.block(w.script, "B", 0, 0, pass);
                          const BehaviorId d = w.kernel_block(w.script, "D", 0, 1, pass);
                          w.link(w.script, w.in(w.script), w.in(a));
                          w.link(w.script, out(0), w.in(b));
                          w.link(w.script, out(1), w.in(d), 1);
                          w.link(w.script, out(1), w.in(b));
                          w.link(w.script, out(3), w.in(d));  // output 2 has no link
                          w.link(w.script, out(3), w.in(b), 2);
                      },
                      7);
                  RECK2_CHECK(t, c.generic.written_out == 1 && c.calls.kernels == 0 && c.calls.without != 0 &&
                                     c.calls.without < c.calls.ordinary);
              });

    suite.run("a delay of 1 before and behind one of 3 in one frame, in a sub-graph whose parent goes on firing",
              [](reck2::test::Suite& t) {
                  compare(
                      t,
                      [](World& w) {
                          const BehaviorId s = w.graph(w.script, "S");
                          const BehaviorId a = w.block(s, "A", 0, 3, [&w](BlockContext& ctx) {
                              const std::int32_t ret = poll(ctx);
                              ctx.activate_output(1, ++w.runs % 2 != 0);
                              ctx.activate_output(2);
                              return ret;
                          });
                          const auto out = [&w, a](std::size_t n) { return w.m.behavior(a)->outputs[n]; };
                          const BehaviorId b = w.block(s, "B", 0, 0, pass);
                          const BehaviorId c = w.block(s, "C", 0, 0, pass);
                          const BehaviorId d = w.block(s, "D", 0, 1, pass);
                          w.link(s, w.in(s), w.in(a));
                          w.link(s, out(0), w.in(b), 1);
                          w.link(s, out(0), w.out(s));
                          w.link(s, out(1), w.in(c), 3);
                          w.link(s, out(2), w.in(d), 1);
                          w.link(s, w.out(d), w.in(b), 1);
                          const BehaviorId after = w.block(w.script, "After", 0, 0, pass);
                          w.link(w.script, w.in(w.script), w.in(s));
                          w.link(w.script, w.out(s), w.in(after));
                      },
                      9);
              });

    suite.run("a delay of 1 into a sub-graph, once written out between its firing and the tail",
              [](reck2::test::Suite& t) {
                  const Ran c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId a = w.block(w.script, "A", 0, 1, poll);
                          const BehaviorId s = w.graph(w.script, "S");
                          const BehaviorId u = w.block(s, "U", 0, 0, pass);
                          const BehaviorId far = w.block(w.script, "Far", 0, 0, pass);
                          const BehaviorId k = w.block(w.script, "K", 0, 0, [&w, far](BlockContext& ctx) {
                              if (++w.runs == 2)
                                  w.store.modify_flags(far, bf::Active, 0);
                              return pass(ctx);
                          });
                          w.link(w.script, w.in(w.script), w.in(a));
                          w.link(w.script, w.out(a), w.in(s), 1);
                          w.link(w.script, w.out(a), w.in(k));
                          w.link(s, w.in(s), w.in(u));
                      },
                      4);
                  RECK2_CHECK(t, c.generic.written_out == 1);
              });

    suite.run("longer delays in flight in every frame: the body walks the list, one look", [](reck2::test::Suite& t) {
        const Ran c = compare(
            t,
            [](World& w) {
                const BehaviorId a = w.block(w.script, "A", 0, 1, poll);
                const BehaviorId loop = w.block(w.script, "Loop", 0, 1, pass);
                const BehaviorId s = w.graph(w.script, "S");
                const BehaviorId u = w.block(s, "U", 0, 1, pass);
                w.link(w.script, w.in(w.script), w.in(a));
                w.link(w.script, w.in(w.script), w.in(loop));
                w.link(w.script, w.out(loop), w.in(loop), 2);
                w.link(w.script, w.out(a), w.in(s), 3);
                w.link(w.script, w.out(a), w.in(loop), 1);  // in the list behind the longer ones
                w.link(s, w.in(s), w.in(u));
                w.link(s, w.out(u), w.out(s), 2);
            },
            12);
        RECK2_CHECK(t, c.generic.looks == 2 && c.generic.not_ready + c.generic.written_out == 0);
    });

    suite.run("two inputs of a sub-graph on at once, in every frame: their delayed links in the graph's order, one look",
              [](reck2::test::Suite& t) {
                  const Ran c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId a = w.block(w.script, "A", 0, 1, poll);
                          const BehaviorId s = w.graph(w.script, "S");
                          const IoId second = w.m.add_input(s, "In2");
                          const BehaviorId u = w.block(s, "U", 0, 0, pass);
                          const BehaviorId v = w.block(s, "V", 0, 0, pass);
                          w.link(s, w.in(s), w.in(u), 2);
                          w.link(s, second, w.in(v), 3);
                          w.link(s, w.in(s), w.in(v), 4);
                          w.link(s, second, w.in(u));
                          w.link(w.script, w.in(w.script), w.in(a));
                          w.link(w.script, w.out(a), w.in(s));
                          w.link(w.script, w.out(a), second, 1);
                      },
                      9);
                  RECK2_CHECK(t, c.generic.looks == 2 && c.generic.not_ready + c.generic.written_out == 0);
              });

    suite.run("the host executes a block that executes its own script: what its return value does to it is news",
              [](reck2::test::Suite& t) {
                  compare(
                      t,
                      [](World& w) {
                          const BehaviorId b = w.block(w.script, "B", 0, 0, [&w](BlockContext& ctx) -> std::int32_t {
                              if (w.runs != 1)
                                  return block_result::ActivateNextFrame;
                              w.runs = 2;
                              ctx.interpreter().execute(w.script);
                              return block_result::Ok;
                          });
                          w.link(w.script, w.in(w.script), w.in(b));
                          w.link(w.script, w.in(w.script), w.in(w.block(w.script, "K", 0, 0, poll)));
                          w.before_frame = [&w, b](int f) {
                              if (f == 2) {
                                  w.runs = 1;
                                  w.interp.execute(b);
                              }
                          };
                      },
                      5);
              });

    suite.run("a block that says it is on the stack already is not put there again", [](reck2::test::Suite& t) {
        compare(
            t,
            [](World& w) {
                const BehaviorId a = w.block(w.script, "A", 0, 1, [&w](BlockContext& ctx) {
                    if (++w.runs == 1)
                        w.store.modify_flags(ctx.block(), bf::Reserved0, 0);
                    return pass(ctx);
                });
                const BehaviorId b = w.block(w.script, "B", 0, 1, [&w](BlockContext& ctx) {
                    ctx.activate_input(0, false);
                    ctx.activate_output(0, w.runs < 3);
                    return block_result::Ok;
                });
                w.link(w.script, w.in(w.script), w.in(a));
                w.link(w.script, w.out(a), w.in(b));
                w.link(w.script, w.out(b), w.in(a));
            },
            3);
    });

    suite.run("the check mode reports a sibling switched on during a call that nobody notified, in that very Execute",
              [](reck2::test::Suite& t) {
                  World w;
                  const BehaviorId far = w.block(w.script, "Far", 0, 0, pass);
                  const BehaviorId a = w.block(w.script, "A", 0, 1, [&](BlockContext&) {
                      if (++w.runs == 2)
                          w.store.behavior(far)->node->bits.set_active(true);
                      return block_result::ActivateNextFrame;
                  });
                  w.link(w.script, w.in(w.script), w.in(a));
                  w.link(w.script, w.out(a), w.in(far), 1);
                  w.lean.emplace(w.m, w.interp, w.cache);
                  w.lean->set_check(true);
                  w.start();
                  w.frame(0);
                  RECK2_CHECK(t, w.lean->counts().disagreements == 0);
                  w.frame(1);
                  RECK2_CHECK(t, w.lean->counts().disagreements != 0);
              });

    suite.run("a countdown somebody writes, in a call or between frames, and tells nobody", [](reck2::test::Suite& t) {
        for (const int delay : {1, 2})
            for (const int left : {-3, 0, 1, 2, 4})
                for (const int when : {1, 2, 3, 4, 5, 6})
                    compare(
                        t,
                        [=](World& w) {
                            const auto late = std::make_shared<LinkId>();
                            const auto write = [&w, late, left] { w.store.link(*late)->down().left = static_cast<std::int16_t>(left); };
                            const BehaviorId a = w.block(w.script, "A", 0, 1, [&w, write, when](BlockContext& c) {
                                ++w.runs;
                                if (w.runs == when)
                                    write();
                                c.activate_output(0, w.runs % 5 == 2);
                                return block_result::ActivateNextFrame;
                            });
                            w.link(w.script, w.in(w.script), w.in(a));
                            *late = w.link(w.script, w.out(a), w.in(w.block(w.script, "B", 0, 0, pass)),
                                           static_cast<std::int16_t>(delay));
                            w.before_frame = [write, when](int f) {
                                if (f == when + 5)
                                    write();
                            };
                        },
                        16);
    });

    suite.run("random programs", [](reck2::test::Suite& t) {
        std::uint64_t stitched = 0;
        for (std::uint32_t seed = 0; seed < 200; ++seed)
            stitched += compare(t, [seed](World& w) { random_program(w, seed); }, 10).stitched;
        RECK2_CHECK(t, !reck2::blocks::stencil_set() || stitched > 1000);
        std::printf("  %llu Executes by stitched code\n", static_cast<unsigned long long>(stitched));
    });

    suite.run("priorities above and below what rests on the stack", [](reck2::test::Suite& t) {
        const Ran c = compare(
            t,
            [](World& w) {
                const BehaviorId a = w.block(w.script, "A", 0, 1, poll);
                const BehaviorId low = w.block(w.script, "Low", -1, 0, pass);
                const BehaviorId mid = w.block(w.script, "Mid", 1, 0, poll);
                const BehaviorId same = w.block(w.script, "Same", 1, 0, pass);
                const BehaviorId high = w.block(w.script, "High", 3, 0, poll);
                const BehaviorId top = w.block(w.script, "Top", 5, 0, pass);
                for (const BehaviorId b : {a, mid, high})
                    w.link(w.script, w.in(w.script), w.in(b));
                for (const BehaviorId b : {low, same, top})
                    w.link(w.script, w.out(a), w.in(b));
                // Children out of their order, so that what rests is, too.
                std::swap(w.m.behavior_mut(w.script)->children[1], w.m.behavior_mut(w.script)->children[4]);
            },
            4);
        RECK2_CHECK(t, c.generic.looks == 1 && c.generic.not_ready == 0);
    });

    suite.run("A second mask word starts in a body, a residual output starts in generic code",
              [](reck2::test::Suite& t) {
                  const Ran many = compare(
                      t,
                      [](World& w) {
                          for (int i = 0; i < 65; ++i)
                              w.link(w.script, w.in(w.script), w.in(w.block(w.script, "B", 0, 0, pass)));
                      },
                      2);
                  RECK2_CHECK(t, many.generic.executes() == 0 && many.generic.looks == 1);
                  const Ran once = compare(
                      t,
                      [](World& w) {
                          const BehaviorId a = w.block(w.script, "A", 0, 1, poll);
                          const BehaviorId b = w.block(w.script, "B", 0, 0, pass);
                          w.link(w.script, w.in(w.script), w.in(a));
                          w.link(w.script, w.out(a), w.in(b));
                          w.before_frame = [&w, a](int f) {
                              if (f == 2)
                                  w.store.set_io(w.out(a), object_flags::IoActive);
                          };
                      },
                      5);
                  RECK2_CHECK(t, once.generic.not_ready == 1 && once.generic.looks == 2);
              });

    suite.run("A wide child returns through a nested graph with the last output open", [](reck2::test::Suite& t) {
        for (const int limit : {0, 8000}) {
            const auto runs = compare(t, [limit](World& w) {
                const auto g = w.graph(w.script, "G");
                const auto a = w.kernel_block(g, "A", 0, 65, [](BlockContext& ctx) {
                    ctx.activate_output(64);
                    return pass(ctx);
                });
                const auto b = w.block(w.script, "B", 1, 1, pass);
                w.link(w.script, w.in(w.script), w.in(g));
                w.link(g, w.in(g), w.in(a));
                w.link(g, w.m.behavior(a)->outputs.back(), w.out(g));
                w.link(w.script, w.out(g), w.in(b));
                w.link(w.script, w.out(b), w.in(g), 1);
                w.interp.set_max_iterations(limit);
            }, 5);
            RECK2_CHECK(t, runs.calls.ordinary && !runs.calls.kernels && !runs.stitched);
        }
    });

    suite.run("something is left over for several Executes: they run the generic code and none of them looks; the "
              "first one after it runs the body",
              [](reck2::test::Suite& t) {
                  // A runs in every frame; C comes behind it with a delay of 5.
                  struct Toy {
                      BehaviorId a, c;
                      LinkId late;
                  };
                  const auto program = [](World& w) {
                      Toy p;
                      p.a = w.block(w.script, "A", 0, 1, [&w](BlockContext& ctx) {
                          const std::int32_t ret = poll(ctx);
                          ctx.activate_output(0, ++w.runs == 1);
                          return ret;
                      });
                      p.c = w.block(w.script, "C", 0, 1, pass);
                      w.link(w.script, w.in(w.script), w.in(p.a));
                      p.late = w.link(w.script, w.out(p.a), w.in(p.c), 5);
                      return p;
                  };
                  struct Case {
                      const char* name;
                      Build build;
                      std::uint64_t looks, left_over;
                  };
                  const Case cases[] = {
                      // The loop runs into the limit in frames 0 to 2; C stays on the stack.
                      {"the stack and RESERVED0 after the loop limit",
                       [](World& w) {
                           w.interp.set_max_iterations(5);
                           const BehaviorId a = w.block(w.script, "A", 0, 1, [&w](BlockContext& ctx) {
                               const std::int32_t ret = poll(ctx);
                               ctx.activate_output(0, ++w.runs < 12);
                               return ret;
                           });
                           const BehaviorId b = w.block(w.script, "B", 0, 1, pass);
                           w.link(w.script, w.in(w.script), w.in(a));
                           w.link(w.script, w.in(w.script), w.in(w.block(w.script, "C", 0, 0, poll)));
                           w.link(w.script, w.out(a), w.in(b));
                           w.link(w.script, w.out(b), w.in(a));
                       },
                       1, 3},
                      // C's output, until C runs in frame 5.
                      {"a child's output somebody opened",
                       [program](World& w) {
                           const Toy p = program(w);
                           w.before_frame = [&w, p](int f) {
                               if (f == 2)
                                   w.store.set_io(w.out(p.c), object_flags::IoActive);
                           };
                       },
                       2, 4},
                      // Its delay edited while it counts down: no reason, the tail goes by the countdown.
                      {"a link with a delay of 1 and a longer countdown",
                       [program](World& w) {
                           const Toy p = program(w);
                           w.before_frame = [&w, p](int f) {
                               if (f == 2)
                                   set_link_delay(w.m, p.late, 1);
                           };
                       },
                       2, 0},
                  };
                  for (const auto& c : cases) {
                      const Ran ran = compare(t, c.build, 9);
                      if (!RECK2_CHECK(t, ran.generic.looks == c.looks && ran.generic.not_ready == c.left_over))
                          std::printf("  %s: %d looks, %d left over\n", c.name, static_cast<int>(ran.generic.looks),
                                      static_cast<int>(ran.generic.not_ready));
                  }
              });

    suite.run("the generic end of a graph stores where its sub-graph stands, which still owes the marks of its body "
              "until it runs again",
              [](reck2::test::Suite& t) {
                  const Ran c = compare(
                      t,
                      [](World& w) {
                          w.interp.set_max_iterations(5);
                          const BehaviorId s = w.graph(w.script, "S");
                          const BehaviorId u = w.block(s, "U", 0, 1, [&w](BlockContext& ctx) {
                              const std::int32_t ret = pass(ctx);
                              ctx.activate_output(0, ++w.runs < 4);  // the limit ends frame 0 after the third
                              return ret;
                          });
                          w.link(s, w.in(s), w.in(u));
                          w.link(s, w.out(u), w.out(s));
                          const BehaviorId a = w.block(w.script, "A", 0, 1, pass);
                          w.link(w.script, w.in(w.script), w.in(s));
                          w.link(w.script, w.out(s), w.in(a));
                          w.link(w.script, w.out(a), w.in(s));
                      },
                      2);
                  RECK2_CHECK(t, c.generic.written_out == 1 && c.generic.looks == 2);
              });

    suite.run("an Execute inside another one stores nothing: a sub-graph run by the host goes on after a block of it has "
              "run the script",
              [](reck2::test::Suite& t) {
                  compare(
                      t,
                      [](World& w) {
                          const BehaviorId s = w.graph(w.script, "S");
                          const BehaviorId u = w.block(s, "U", 0, 1, [&w](BlockContext& ctx) {
                              if (std::exchange(w.runs, 0) == 1)
                                  ctx.interpreter().execute(w.script);
                              return pass(ctx);
                          });
                          w.link(s, w.in(s), w.in(u));
                          w.link(s, w.out(u), w.in(w.block(s, "V", 0, 0, poll)));
                          w.link(w.script, w.in(w.script), w.in(w.block(w.script, "K", 0, 0, poll)));
                          w.before_frame = [&w, s](int f) {
                              if (f != 2)
                                  return;
                              w.runs = 1;
                              w.store.set_io(w.in(s), object_flags::IoActive);
                              w.interp.execute(s);
                          };
                      },
                      5);
              });

    suite.run("whoever writes what a scheduler reads, or reads what a body owes, says so first", [](reck2::test::Suite& t) {
        struct Listener final : reck2::state::ChangeListener {
            int touches = 0;
            int looks = 0;
            void added(BehaviorId) override {}
            void touched(Ref, BehaviorId) override { ++touches; }
            void reading(Ref) override { ++looks; }
        };
        using reck2::state::ItemKind;
        using reck2::state::LinkState;
        namespace lf = reck2::program::link_old_flags;
        const auto item = [](World& w, ItemKind kind, Ref entry) {
            reck2::state::item_value(w.m, w.store, {kind, entry, w.script});
        };
        struct Case {
            const char* name;
            int touches;
            int looks;
            std::function<void(World&, BehaviorId a, LinkId l)> run;
        };
        const Case cases[] = {
            {"flags", 1, 1, [](World& w, BehaviorId a, LinkId) { w.store.modify_flags(a, bf::WaitsForMessage, 0); }},
            {"the same flags", 0, 1, [](World& w, BehaviorId a, LinkId) { w.store.modify_flags(a, 0, bf::Active); }},
            {"flags the scheduler does not read", 0, 0,
             [](World& w, BehaviorId a, LinkId) { w.store.modify_flags(a, bf::ExecutedLastFrame, 0); }},
            {"IO", 1, 0, [](World& w, BehaviorId a, LinkId) { w.store.set_io(w.in(a), object_flags::IoActive); }},
            {"link", 1, 1, [](World& w, BehaviorId, LinkId l) { w.store.set_link(l, LinkState{5, 0, 0}); }},
            {"delayed list", 1, 1, [](World& w, BehaviorId, LinkId l) { w.store.set_lists(w.script, {l}, {}); }},
            {"IN_DELAYED_LIST off", 1, 2, [](World& w, BehaviorId, LinkId l) {
                 *w.store.link(l) = LinkState{1, lf::InDelayedList, 0};
                 w.store.clear_in_delayed_list(l);
             }},
            {"a link out of the delayed list", 1, 2, [](World& w, BehaviorId, LinkId l) {
                 w.store.behavior(w.script)->delayed = {l};
                 w.store.remove_delayed(w.script, l);
             }},
            {"activate", 1, 2, [](World& w, BehaviorId a, LinkId) { w.interp.activate(a, true, false); }},
            {"reset", 2, 7, [](World& w, BehaviorId, LinkId) { w.interp.reset(w.script); }},
            {"Execute of a block", 1, 0, [](World& w, BehaviorId a, LinkId) { w.interp.execute(a); }},
            {"a kernel's own input", 1, 0,
             [](World& w, BehaviorId a, LinkId) { BlockContext(w.interp, a).activate_input(0); }},
            {"copy", 0, 1, [](World& w, BehaviorId, LinkId) { Store copy(w.store); }},
            {"copy and compare", 0, 2, [](World& w, BehaviorId, LinkId) { (void)(w.store == Store(w.store)); }},
            {"copy and compare, on the right", 0, 2,
             [](World& w, BehaviorId, LinkId) { (void)(Store(w.store) == w.store); }},
            {"restore", 1, 1, [](World& w, BehaviorId, LinkId) { w.store.restore(Store(w.store)); }},
            {"sync", 0, 1, [](World& w, BehaviorId, LinkId) { w.store.sync(w.m); }},
            {"mirror: flags", 0, 1, [&item](World& w, BehaviorId a, LinkId) { item(w, ItemKind::BehaviorFlags, a); }},
            {"mirror: link", 0, 1, [&item](World& w, BehaviorId, LinkId l) { item(w, ItemKind::Link, l); }},
            {"mirror: lists", 0, 1, [&item](World& w, BehaviorId, LinkId) { item(w, ItemKind::GraphBookkeeping, w.script); }},
        };
        for (const Case& c : cases) {
            World w;
            const BehaviorId a = w.block(w.script, "A", 0, 0, [](BlockContext&) { return block_result::Ok; });
            const LinkId l = w.link(w.script, w.in(w.script), w.in(a), 2);
            w.store.add_script(w.m, w.script);
            w.store.modify_flags(a, bf::LaunchedOnce, 0);
            Listener listener;
            w.store.set_listener(&listener);
            c.run(w, a, l);
            w.store.set_listener(nullptr);
            if (!RECK2_CHECK(t, listener.touches == c.touches && listener.looks == c.looks))
                std::printf("  %s: %d written, %d read\n", c.name, listener.touches, listener.looks);
        }
    });

    // The signature table and the reach of a local call (lean-code.md section
    // 11), which the replay's check uses.
    suite.run("a local call reaches the block's own part, the operations its inputs read and the destinations of "
              "what it writes; a row covers its prototype's own function at its version only",
              [](reck2::test::Suite& t) {
                  World w;
                  constexpr Guid Int{0x5a5a0001, 0x00000001};
                  const PrototypeId test = w.m.add_prototype({0x17d66d26, 0x726b7dec}, 0x00010000);  // "Test"
                  const BehaviorId b = w.m.add_block(w.script, test, "T");
                  w.m.add_input(b, "In");
                  w.m.add_output(b, "Out");
                  const ParamInId in = w.m.add_input_param(b, Int, "A");
                  const ParamId out = w.m.add_output_param(b, Int, "R");
                  const ParamId dest = w.m.add_local_param(w.script, Int, "Dest");
                  const ParamId far = w.m.add_local_param(w.script, Int, "Far");
                  w.m.add_destination_raw(out, dest);
                  // A reads op1's output, whose first input reads op2's; op2 reads Far.
                  const Operation op1 = *w.m.operation(w.m.add_operation(w.script, {1, 1}, Int, Int, Int));
                  const Operation op2 = *w.m.operation(w.m.add_operation(w.script, {1, 1}, Int, Int, Int));
                  w.m.set_source_raw(in, op1.out);
                  w.m.set_source_raw(op1.in1, op2.out);
                  w.m.set_source_raw(op2.in1, far);
                  const BehaviorId c = w.block(w.script, "C", 0, 1, pass);

                  const reck2::lean::Reach r = reck2::lean::reach(w.m, w.interp.values(), b);
                  const auto has = [&r](Ref e) { return std::find(r.entries.begin(), r.entries.end(), e) != r.entries.end(); };
                  RECK2_CHECK(t, has(w.in(b)) && has(w.out(b)) && has(in) && has(out) && has(dest));
                  RECK2_CHECK(t, has(op1.out) && has(op2.out) && r.entries.size() == 7);
                  RECK2_CHECK(t, !has(op1.in1) && !has(far) && !has(w.in(c)));
                  using reck2::state::ItemKind;
                  RECK2_CHECK(t, reck2::lean::may_change(r, {ItemKind::BehaviorFlags, b, b}, bf::Active | bf::WaitsForMessage));
                  RECK2_CHECK(t, !reck2::lean::may_change(r, {ItemKind::BehaviorFlags, b, b}, bf::Reserved0));
                  RECK2_CHECK(t, !reck2::lean::may_change(r, {ItemKind::BehaviorFlags, c, c}, 0));
                  RECK2_CHECK(t, !reck2::lean::may_change(r, {ItemKind::InputIo, w.in(c), c}, 0));

                  const auto row_of = [&w](BehaviorId block, const char* name = nullptr) {
                      return reck2::lean::signature_of(w.m, block, name);
                  };
                  RECK2_CHECK(t, row_of(b) == nullptr);  // no function
                  w.m.behavior_mut(b)->function = Kernel{test, 0};
                  const reck2::lean::BlockRow* row = row_of(b);
                  RECK2_CHECK(t, row && std::string(row->name) == "Test");
                  w.m.behavior_mut(b)->function = Kernel{{}, 7};  // a host function
                  RECK2_CHECK(t, row_of(b) == nullptr && row_of(b, "Another") == nullptr);
                  w.m.behavior_mut(b)->function = Kernel{test, 0};
                  w.m.behavior_mut(b)->prototype = w.m.add_prototype({0x17d66d26, 0x726b7dec}, 0x00020000);
                  RECK2_CHECK(t, row_of(b) == nullptr);
              });

    suite.run("a function a callback put in goes by the name its row lists; one no row lists by its host's number",
              [](reck2::test::Suite& t) {
                  using Function = reck2::lean::Source::Function;
                  World w;
                  constexpr Guid Interpolator{0x35503950, 0x2dde7a65};
                  const BehaviorId b = w.m.add_block(w.script, w.m.add_prototype(Interpolator, 0x00010000), "I");
                  w.kernels.name_host(7, "InterpolatorVector");
                  w.kernels.name_host(8, "Another");
                  const auto installed = [&w, b](std::uint32_t host) {
                      w.m.behavior_mut(b)->function = Kernel{{}, host};
                      w.store.sync(w.m);
                      const reck2::vm::GraphDriver names(w.m, w.interp, w.cache);
                      return reck2::own::OwnGraph(w.m, w.store.nodes(), &names).function(*w.store.nodes().find(b));
                  };
                  const Function listed{Interpolator, 0x00010000, "InterpolatorVector", 0};
                  const Function other{{}, 0, {}, 8};
                  const Function unnamed{{}, 0, {}, 9};
                  RECK2_CHECK(t, installed(7) == listed && installed(8) == other && installed(9) == unnamed);
              });

    suite.run("a restore puts back the stack that the loop limit left, on lean code too", [](reck2::test::Suite& t) {
        World w;
        const BehaviorId a = w.block(w.script, "A", 0, 1, pass);
        const BehaviorId b = w.block(w.script, "B", 0, 1, pass);
        w.link(w.script, w.in(w.script), w.in(a));
        w.link(w.script, w.out(a), w.in(b));
        w.link(w.script, w.out(a), w.in(w.block(w.script, "Last", -5, 0, pass)));
        w.link(w.script, w.out(b), w.in(a));
        w.lean.emplace(w.m, w.interp, w.cache);
        w.start();
        w.interp.set_max_iterations(5);
        const Store before(w.store);
        w.frame(0);
        const Store after(w.store);
        RECK2_CHECK(t, before.behavior(w.script)->stack.empty() && !after.behavior(w.script)->stack.empty());
        RECK2_CHECK(t, w.store.restore(before) && w.store == before);
        RECK2_CHECK(t, w.store.restore(after) && w.store == after);
        w.store.set_lists(w.script, {}, {});
        RECK2_CHECK(t, Store(w.store).behavior(w.script)->stack.empty());
    });

    suite.run("which blocks a body calls by their kernel", [](reck2::test::Suite& t) {
        struct Case {
            const char* name;
            Guid prototype;
            std::uint32_t version;
            int outs;
            const char* function;  // null: the prototype's
            bool kernel;
        };
        const Case cases[] = {
            {"Test", {0x17d66d26, 0x726b7dec}, 0x00010000, 2, nullptr, true},
            {"Test, 64 outputs", {0x17d66d26, 0x726b7dec}, 0x00010000, 64, nullptr, true},
            {"Test, 65 outputs", {0x17d66d26, 0x726b7dec}, 0x00010000, 65, nullptr, false},
            {"Test, a version without a row", {0x17d66d26, 0x726b7dec}, 0x00020000, 2, nullptr, false},
            {"Test, a host's function", {0x17d66d26, 0x726b7dec}, 0x00010000, 2, "Another", false},
            {"Interpolator, a function its row lists", {0x35503950, 0x2dde7a65}, 0x00010000, 1, "InterpolatorInt", true},
            {"2D Text, no kernel", {0x055b29fe, 0x662d5ca0}, 0x00020000, 1, nullptr, false},
            {"Wait Message, its output is opened from outside", {0x4587ffee, 0x4587ffdd}, 0x00010000, 1, nullptr, false},
            {"TT Extra, it switches other scripts", {0x36106bd9, 0x51813906}, 0x00010000, 3, nullptr, false},
        };
        for (const Case& c : cases) {
            World w;
            const BehaviorId b = w.block(w.script, "B", 0, c.outs, pass);
            const PrototypeId prototype = w.m.add_prototype(c.prototype, c.version);
            w.m.behavior_mut(b)->prototype = prototype;
            if (c.function)
                w.kernels.name_host(w.m.behavior(b)->function.host, c.function);
            else
                w.m.behavior_mut(b)->function = Kernel{prototype, 0};
            w.lean.emplace(w.m, w.interp, w.cache);
            w.store.add_script(w.m, w.script);
            w.interp.prepare();
            const auto* const made = w.lean->instance(w.script);
            if (!RECK2_CHECK(t, made && made->code->bodies[0].children[0].kernel == c.kernel))
                std::printf("  %s\n", c.name);
            const auto without = w.cache.get(source(w, {.kernels = false}));
            RECK2_CHECK(t, !without->code().bodies[0].children[0].kernel);
        }
    });

    // The read side of the signatures: a call reaching an operation of the
    // operation table is opaque, whatever its row; so is an Op whose operation
    // cannot be told, and a call that reads through another root's entries.
    suite.run("a call that reaches an operation reading script state is opaque; an Op runs the operation its GUID "
              "locals name",
              [](reck2::test::Suite& t) {
                  World w;
                  constexpr Guid Int{0x5a5a0001, 0x00000001};
                  constexpr Guid IsActive{0x2f6e7455, 0x5fb82ac8};
                  const PrototypeId test = w.m.add_prototype({0x17d66d26, 0x726b7dec}, 0x00010000);  // "Test"
                  const BehaviorId b = w.m.add_block(w.script, test, "T");
                  w.m.behavior_mut(b)->function = Kernel{test, 0};
                  const ParamInId in = w.m.add_input_param(b, Int, "A");
                  const OperationId op1 = w.m.add_operation(w.script, {1, 1}, Int, Int, Int);
                  w.m.set_source_raw(in, w.m.operation(op1)->out);
                  const PrototypeId opp = w.m.add_prototype({0x2d5d6d01, 0x6a353eb0}, 0x00020000);  // "Op"
                  const BehaviorId op = w.m.add_block(w.script, opp, "Op");
                  w.m.behavior_mut(op)->function = Kernel{opp, 0};
                  for (const char* name : {"fct", "guid1", "guid2"})
                      w.m.add_local_param(op, Int, name);
                  const auto local = [&w](BehaviorId block) {
                      const reck2::lean::BlockRow* row = reck2::lean::signature_of(w.m, block, nullptr);
                      return row && reck2::lean::local_block(w.m, w.interp.values(), block, *row);
                  };
                  RECK2_CHECK(t, local(b));
                  RECK2_CHECK(t, !local(op));  // no state: not told
                  // Another root's operation, or its input as op1's source:
                  // the call leaves its script.
                  const BehaviorId other = w.m.add_graph({}, "Other");
                  const OperationId op2 = w.m.add_operation(other, {1, 1}, Int, Int, Int);
                  w.m.set_source_raw(in, w.m.operation(op2)->out);
                  RECK2_CHECK(t, !local(b));
                  w.m.set_source_raw(in, w.m.operation(op1)->out);
                  w.m.share_source_raw(w.m.operation(op1)->in1, w.m.operation(op2)->in1);
                  RECK2_CHECK(t, !local(b));
                  w.m.set_source_raw(w.m.operation(op1)->in1, {});
                  RECK2_CHECK(t, local(b));
                  w.m.operation_mut(op1)->operation = IsActive;
                  RECK2_CHECK(t, !local(b));
                  w.store.add_script(w.m, w.script);
                  const auto guid = [&w, op](Guid g) {
                      for (std::size_t k = 0; k < 2; ++k) {
                          const std::uint32_t d = k == 0 ? g.d1 : g.d2;
                          const std::uint8_t bytes[4] = {static_cast<std::uint8_t>(d), static_cast<std::uint8_t>(d >> 8),
                                                         static_cast<std::uint8_t>(d >> 16), static_cast<std::uint8_t>(d >> 24)};
                          w.store.set_value_raw(w.m.behavior(op)->local_params[k + 1], bytes);
                      }
                  };
                  guid({1, 1});
                  RECK2_CHECK(t, local(op));
                  guid(IsActive);
                  RECK2_CHECK(t, !local(op));
              });

    suite.run("printed code: a graph with a child graph, two links with a delay and no site is this text, twice",
              [](reck2::test::Suite& t) {
                  const Printed toy(false);
                  const std::string text = print_cpp("graph", toy.script, reck2::lean::InLayout(toy.script));
                  as_expected(t, text, "printed_graph.cpp");
                  RECK2_CHECK(t, text == print_cpp("graph", toy.script, reck2::lean::InLayout(toy.script)));
              });

    suite.run("the same script as a list of stencils: each with where it goes on, what goes into its holes, and nothing of this process",
              [](reck2::test::Suite& t) {
                  struct NoForms final : reck2::lean::FormSet {
                      std::optional<std::uint32_t> find(std::span<const std::uint32_t>) const override { return std::nullopt; }
                  };
                  const Printed toy(false);
                  const reck2::lean::InLayout placement(toy.script);
                  RECK2_CHECK(t, without_stencil(toy.script, placement, NoForms()).empty());  // it has no sites
                  const reck2::lean::Operations all = operations_of(toy.script, placement, NoForms(), false);
                  const std::vector<std::string> names = reck2::lean::fixed_stencils();
                  std::string text;
                  for (std::size_t i = 0; i < all.graphs.size(); ++i) {
                      const auto& g = all.graphs[i];
                      text += std::format("graph {}: at {}, queue {}, begins {}, children", i, g.at, g.queue, g.begin);
                      for (const std::uint32_t child : g.children)
                          text += std::format(" {}", child);
                      for (const std::int32_t priority : g.priorities)
                          text += std::format(" priority {}", priority);
                      text += '\n';
                  }
                  for (std::size_t i = 0; i < all.list.size(); ++i) {
                      const auto& o = all.list[i];
                      const auto place = [](std::uint32_t at) { return at == reck2::lean::Operations::Nowhere ? "-" : std::to_string(at); };
                      text += std::format("{}: {} next {} other {} graph {}:", i, names[o.stencil], place(o.next), place(o.other), o.graph);
                      const std::size_t end = i + 1 < all.list.size() ? all.list[i + 1].values : all.values.size();
                      for (std::size_t v = o.values; v < end; ++v)
                          text += std::format(" {}", all.values[v]);
                      text += '\n';
                  }
                  as_expected(t, text, "operations.txt");
              });

    suite.run("generic code, bodies and printed code run one script on its block and leave the same in it",
              [](reck2::test::Suite& t) {
                  World reference;
                  World generic;
                  World body;
                  World printed;
                  LinkId link;
                  for (World* w : {&reference, &generic, &body, &printed})
                      link = script_to_print(*w);
                  generic.lean.emplace(generic.m, generic.interp, generic.cache, reck2::lean::Options{.generic_only = true});
                  body.lean.emplace(body.m, body.interp, body.cache);
                  printed.lean.emplace(printed.m, printed.interp, printed.cache);
                  printed.lean->code = &reck2_code_tested;
                  for (World* w : {&reference, &generic, &body, &printed})
                      w->start();
                  bool waited = false;
                  constexpr int Frames = 12;
                  for (int f = 0; f < Frames; ++f) {
                      if (f == 5)  // somebody gives the link with a delay of 1 another turn
                          for (World* w : {&reference, &generic, &body, &printed})
                              w->store.nodes().find(link)->down->left = 2;
                      const std::int32_t ret = reference.frame(f);
                      for (World* w : {&generic, &body, &printed}) {
                          RECK2_CHECK(t, w->frame(f) == ret);
                          RECK2_CHECK(t, same_results(reference, *w) && w->log == reference.log);
                      }
                      waited |= printed.store.nodes().find(link)->down->waiting != 0;
                  }
                  RECK2_CHECK(t, waited);
                  RECK2_CHECK(t, generic.lean->generic().executes() > 0 && body.lean->generic().executes() == 0);
                  RECK2_CHECK(t, printed.lean->printed() == Frames && printed.lean->ran.left == 0);
              });

    // By the printed code of this program or by what is stitched here.
    const auto left_on_the_way = [](bool by_fault, bool stitches = false) {
        return [by_fault, stitches](reck2::test::Suite& t) {
            const auto code = stitches ? stencils() : nullptr;
            if (stitches && !code)
                return;
            for (const std::uint64_t every : {1u, 2u, 3u, 5u}) {
                World reference;
                World printed;
                for (World* w : {&reference, &printed})
                    script_to_print(*w);
                printed.lean.emplace(printed.m, printed.interp, printed.cache);
                printed.lean->code = &reck2_code_tested;
                printed.lean->stencils = code.get();
                printed.lean->leave_every = every;
                printed.lean->by_fault = by_fault;
                for (World* w : {&reference, &printed})
                    w->start();
                constexpr int Frames = 30;
                for (int f = 0; f < Frames; ++f) {
                    RECK2_CHECK(t, reference.frame(f) == printed.frame(f));
                    RECK2_CHECK(t, same_results(reference, printed) && printed.log == reference.log);
                }
                RECK2_CHECK(t, printed.lean->printed() == Frames && printed.lean->ran.left > Frames / (every + 1));
                RECK2_CHECK(t, every != 1 || printed.lean->ran.left == Frames);
            }
        };
    };
    suite.run("printed code left by a notice at every place, or at every n-th, does what the interpreter does, and the next "
              "Execute is printed again",
              left_on_the_way(false));
    suite.run("printed code left by a fault, the same", left_on_the_way(true));
    suite.run("stitched code left by a notice, the same", left_on_the_way(false, true));
    suite.run("stitched code left by a fault, the same: the system finds its way through it to the guard", left_on_the_way(true, true));

    const auto at_the_limit = [](bool stitches) {
        return [stitches](reck2::test::Suite& t) {
                  const auto code = stitches ? stencils() : nullptr;
                  if (stitches && !code)
                      return;
                  World reference;
                  World printed;
                  for (World* w : {&reference, &printed}) {
                      script_to_print(*w);
                      w->interp.set_max_iterations(0);  // one child in an Execute
                  }
                  printed.lean.emplace(printed.m, printed.interp, printed.cache);
                  printed.lean->code = &reck2_code_tested;
                  printed.lean->stencils = code.get();
                  for (World* w : {&reference, &printed})
                      w->start();
                  RECK2_CHECK(t, reference.frame(0) == block_result::InfiniteLoop && printed.frame(0) == block_result::InfiniteLoop);
                  RECK2_CHECK(t, printed.lean->ran.left == 1 && printed.log == std::vector<std::string>{"A"});
                  RECK2_CHECK(t, same_results(reference, printed) && printed.log == reference.log);
                  for (int f = 1; f < 6; ++f) {
                      RECK2_CHECK(t, reference.frame(f) == printed.frame(f));
                      RECK2_CHECK(t, same_results(reference, printed) && printed.log == reference.log);
                  }
                  RECK2_CHECK(t, printed.log.size() > 3);
        };
    };
    suite.run("printed code at the loop limit: the child that was next does not run and is left on the stack, and interpreted "
              "code goes on from there",
              at_the_limit(false));
    suite.run("stitched code at the loop limit, the same", at_the_limit(true));

    const auto meddled_with = [](bool stitches) {
        return [stitches](reck2::test::Suite& t) {
                  std::uint64_t left = 0, after_an_edit = 0, ended = 0;
                  for (std::uint32_t seed = 0; seed < 400; ++seed) {
                      const auto code = stitches ? stencils() : nullptr;
                      if (stitches && !code)
                          return;
                      World reference;
                      World printed;
                      for (World* w : {&reference, &printed}) {
                          script_to_print(*w, std::make_shared<Toy>(Toy{*w, std::mt19937(seed), true}));
                          w->interp.set_max_iterations(seed % 4 == 3 ? 20 : static_cast<std::int32_t>(seed % 4));
                          w->before_frame = [w](int) {
                              w->interp.activate(w->script, true, false);
                              w->store.set_io(w->in(w->script), object_flags::IoActive);
                          };
                      }
                      printed.lean.emplace(printed.m, printed.interp, printed.cache);
                      printed.lean->code = &reck2_code_tested;
                      printed.lean->stencils = code.get();
                      for (World* w : {&reference, &printed})
                          w->start();
                      std::uint64_t edits = printed.m.edits();
                      std::uint64_t before = 0;
                      for (int f = 0; f < 40; ++f) {
                          const std::int32_t ret = reference.frame(f);
                          const bool same = ret == printed.frame(f) && same_results(reference, printed) && printed.log == reference.log;
                          if (!RECK2_CHECK(t, same)) {
                              std::printf("  seed %u, frame %d\n", seed, f);
                              break;
                          }
                          ended += ret == block_result::InfiniteLoop;
                          if (before == 0 && std::exchange(edits, printed.m.edits()) != edits)
                              before = printed.lean->printed();
                      }
                      left += printed.lean->ran.left;
                      after_an_edit += before == 0 ? 0 : printed.lean->printed() - before;
                  }
                  RECK2_CHECK(t, left > 1000 && after_an_edit > 1000 && ended > 100);
                  std::printf("  %llu Executes left, %llu printed after an edit, %llu ended at the limit\n",
                              static_cast<unsigned long long>(left), static_cast<unsigned long long>(after_an_edit),
                              static_cast<unsigned long long>(ended));
        };
    };
    suite.run("printed code whose blocks write, execute and edit what is not theirs, with loop limits that are hit in every graph",
              meddled_with(false));
    suite.run("stitched code whose blocks do that, stitched anew after each edit", meddled_with(true));

    suite.run("random programs on stitched code", small_stitched);
    suite.run("random programs of graphs with some 32 children on stitched code", large_stitched);
    suite.run("memory for code is written, then run", written_then_run);

    suite.run("a library of printed scripts: taken only with the engine's own head, of two rows with one key the first; its texts",
              [](reck2::test::Suite& t) {
                  static constexpr std::uint32_t KeyA[] = {1, 2}, KeyB[] = {1, 2, 0};
                  static constexpr native::Code a{KeyA, nullptr, nullptr}, again{KeyA, nullptr, nullptr}, b{KeyB, nullptr, nullptr};
                  static constexpr native::Row rows[] = {{"one", &a}, {"namesake", &again}, {"one", &b}};
                  const native::Library library{native::LibraryFormat, "engine", "options", "needs", "an edit", "a pass(1)", rows, nullptr};
                  const reck2::lean::Head head{"engine", "options", "needs", "an edit", "a pass(1)"};
                  RECK2_CHECK(t, reck2::lean::why_refused(library, head).empty());
                  RECK2_CHECK(t, reck2::lean::compatible_engine("71ebc2c1343c-windows-amd64-msvc", "760710e7fbb6-windows-amd64-msvc"));
                  RECK2_CHECK(t, !reck2::lean::compatible_engine("71ebc2c1343c-windows-x86-msvc", "760710e7fbb6-windows-amd64-msvc"));
                  RECK2_CHECK(t, !reck2::lean::compatible_engine("760710e7fbb6-windows-amd64-msvc", "71ebc2c1343c-windows-amd64-msvc"));
                  RECK2_CHECK(t, reck2::lean::why_refused(library, {"engine2", "options", "needs"}).starts_with("its line engine is another from byte 6"));
                  RECK2_CHECK(t, reck2::lean::why_refused(library, {"engine", "options more", "needs"}).starts_with("its line options "));
                  RECK2_CHECK(t, reck2::lean::why_refused(library, {"engine", "options", "Needs"}).starts_with("its line needs "));
                  RECK2_CHECK(t, reck2::lean::why_refused(library, {"engine", "options", "needs", "none", "a pass(1)"}).starts_with("its line edits "));
                  RECK2_CHECK(t, reck2::lean::why_refused(library, {"engine", "options", "needs", "an edit", "a pass(2)"}).starts_with("its line passes "));
                  native::Library newer = library;
                  ++newer.format;
                  RECK2_CHECK(t, reck2::lean::why_refused(newer, head).starts_with("its table has the format"));

                  reck2::lean::Scripts scripts;
                  scripts.add(library);
                  RECK2_CHECK(t, scripts.find(KeyA) == &a && scripts.find(KeyB) == &b && !scripts.find(std::span(KeyA).first(1)));
                  RECK2_CHECK(t, scripts.called("one") == 2 && scripts.called("namesake") == 0);

                  RECK2_CHECK(t, reck2::lean::read_head(head_text(head)) == head && !reck2::lean::read_head(head_text(head) + "more"));
                  RECK2_CHECK(t, reck2::lean::manifest(library, "00ff") == "reck2-library 3\nengine engine\noptions options\nneeds needs\nedits an edit\npasses a pass(1)\nsha256 00ff\n"
                                                              "script one 1 2\nscript namesake 1 2\nscript one 1 2 0\n");
              });

    suite.run("printed code: with a site for the one block whose row has one (site_test compiles one); the key holds the layout",
              [](reck2::test::Suite& t) {
                  Printed toy(true);
                  as_expected(t, toy.text("site"), "printed_site.cpp");
                  const std::vector<std::uint32_t> key = key_of(toy.script, toy.places);
                  RECK2_CHECK(t, key == key_of(toy.script, toy.places));
                  // A function no prototype gives has a number that is each process's own.
                  const auto numbered = [&](std::uint32_t number) {
                      reck2::lean::Source other = toy.script.source;
                      std::ranges::find_if(other.behaviors, [](const auto& b) { return b.function.host != 0; })->function.host = number;
                      return key_of(reck2::lean::Compiled(std::move(other)), toy.places);
                  };
                  RECK2_CHECK(t, key == numbered(1) && key == numbered(1000) && key != numbered(0));
                  toy.places.base = 8;
                  RECK2_CHECK(t, key != key_of(toy.script, toy.places));
              });

    return suite.finish();
}
