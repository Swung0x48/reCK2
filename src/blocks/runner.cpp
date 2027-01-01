#include "reck2/blocks/runner.hpp"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstring>
#include <utility>

#include "../classes/access.hpp"
#include "VxTimeProfiler.h"
#include "printed.hpp"

// The stand-in world is built from headers without reCK2's patches, which have no profile.
#if __has_include("CKScriptProfile.h")
#include "CKScriptProfile.h"
#define RECK2_SCRIPT_PROFILE
#endif

namespace reck2::blocks {

namespace {

namespace bf = program::behavior_flags;
using own::Access;

// A fault in a block ends its call and nothing else, as in CK, which catches it where the compiler can.
int guarded(CKBEHAVIORFCT function, CKBehavior& block, const CKBehaviorContext& context) {
#if defined(_MSC_VER)
    __try {
        return function(context);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        block.ErrorMessage(const_cast<CKSTRING>("Error"), const_cast<CKSTRING>("Execution"));
        return CKBR_OK;
    }
#else
    (void)block;
    return function(context);
#endif
}

// CheckBehaviorActivity's end: a script that is done is active in its scene no more.
void sleep_in_scene(CKContext& context, CKBehavior* script) {
    CKScene* const scene = context.GetCurrentScene();
    if (CKSceneObjectDesc* const desc = scene && script ? scene->GetSceneObjectDesc(script) : nullptr)
        desc->m_Global &= ~static_cast<CKDWORD>(CK_SCENEOBJECT_ACTIVE);
}

}  // namespace

GraphRunner::GraphRunner(CKContext& context, const std::vector<Kernel>& all, bool use)
    : ck_(context), manager_(*context.GetBehaviorManager()), engine_(Access::engine(&context)), all_(all),
      host_(engine_.scripts.module, engine_.scripts.nodes, *this), driver_(host_, cache_, {.kernels = use}) {
    std::erase_if(all_, [](const Kernel& k) { return !row_of(k); });
    if (use)
        kernels_.emplace(engine_.scripts.module, engine_.scripts.nodes, all_);
    engine_.interpreter.reset();
    engine_.scripts.module.watch(*this);
    engine_.runner = this;
}

GraphRunner::~GraphRunner() {
    if (engine_.runner == this)
        engine_.runner = nullptr;
    engine_.scripts.module.unwatch(*this);
}

// ---- the scripts

bool GraphRunner::ready() {
    if (!waiting_.empty()) {
        for (const program::BehaviorId script : std::exchange(waiting_, {}))
            driver_.added(script);
        again_();
    }
    prepare();
    return waiting_.empty();
}

// A script that was edited has to be made again, and a new one is among the edited.
void GraphRunner::prepare() {
    program::Module& m = engine_.scripts.module;
    if (!m.any_edited() && driver_.prepared())
        return;
    for (const program::BehaviorId root : m.take_edited())
        if (const program::Behavior* const b = m.behavior(root); b && b->flags & bf::Script && !leave_out(root))
            driver_.added(root);
    if (!printed_)
        return driver_.prepare();
    driver_.prepare([this](Instance& script) {
        const auto start = std::chrono::steady_clock::now();
        printed_->give(script);
        made(std::chrono::steady_clock::now() - start);
        return std::ranges::find(waiting_, script.records.behaviors[0]->id) != waiting_.end();
    });
}

void GraphRunner::use_printed(FindPrinted find, std::function<void()> again) {
    again_ = std::move(again);
    printed_ = std::make_unique<Printed>(*this, ck_, engine_, std::move(find));
}

void GraphRunner::wait(program::BehaviorId script) {
    if (std::ranges::find(waiting_, script) == waiting_.end())
        waiting_.push_back(script);
}

// ---- the passes

namespace {

const char* name_of(CKObject* object) { return object->GetName() ? object->GetName() : ""; }

bool inside(CKBehavior* block, const StandIn& by) {
    for (CKBehavior* graph = block->GetParent(); graph; graph = graph->GetParent())
        for (const char* const wanted : by.graphs)
            if (wanted && !std::strcmp(name_of(graph), wanted))
                return true;
    return false;
}

}  // namespace

std::string GraphRunner::use_passes(Changes& changes) {
    std::string refused;
    std::vector<Pass> passes;
    std::vector<LeaveOut> left_out;
    for (Change& change : changes.rows_) {
        if (change.outcome.is != Outcome::Is::Due)
            continue;
        if (const LeaveOut* const out = std::get_if<LeaveOut>(&change.what)) {
            left_out.push_back(*out);
        } else if (const StandIn* const by = std::get_if<StandIn>(&change.what)) {
            if (!by->function || !CKGetPrototypeFromGuid(by->kind)) {
                change.outcome = {Outcome::Is::Refused, "no block of its kind is registered, or none that stands in"};
                refused += change.name + ": " + change.outcome.why + '\n';
                continue;
            }
            const std::uint32_t number = engine_.number(reinterpret_cast<own::Engine::Function>(by->function));
            passes.push_back({*by, number, function_name(number) != nullptr});
        } else {
            continue;
        }
        change.outcome.is = Outcome::Is::Applied;
    }
    if (!refused.empty())
        return refused;
    passes_ = std::move(passes);
    left_out_ = std::move(left_out);
    changes_ = &changes;
    changes.file_loaded_ = [this] { file_loaded(); };
    return {};
}

const GraphRunner::Pass* GraphRunner::pass_of(CKBehavior* block) const {
    if (passes_.empty())
        return nullptr;
    const CKGUID kind = block->GetPrototypeGuid();
    for (const Pass& pass : passes_)
        if (kind == pass.by.kind && (!pass.by.graphs[0] || inside(block, pass.by)))
            return &pass;
    return nullptr;
}

std::uint32_t GraphRunner::stand_in(program::BehaviorId block) const {
    CKBehavior* const b = object(block);
    const Pass* const pass = b ? pass_of(b) : nullptr;
    return pass ? pass->function : 0;
}

void GraphRunner::file_loaded() {
    for (const program::BehaviorId root : engine_.scripts.module.edited())
        leave_out(root);
}

bool GraphRunner::leave_out(program::BehaviorId script) {
    CKBehavior* const s = left_out_.empty() ? nullptr : object(script);
    if (!s || s->GetType() != CKBEHAVIORTYPE_SCRIPT ||
        std::ranges::none_of(left_out_, [&](const LeaveOut& out) { return out.is(name_of(s)); }))
        return false;
    s->ModifyFlags(bf::Skipped, 0);
    return true;
}

lean::Ran* GraphRunner::ran_of(CKBehavior* script) {
    const auto found = script && script->GetName() ? ran_.find(script->GetName()) : ran_.end();
    if (found == ran_.end())
        return nullptr;
    return printed_->edited_since(Access::id(script)) ? &found->second.edited : &found->second.first;
}

void GraphRunner::ran_on_the_spot(own::Node& graph) {
    const program::Behavior* const b = engine_.scripts.module.behavior(graph.id);
    Instance* const made = driver_.instance(graph);
    if (!b || !(b->flags & bf::Script) || !made)
        return;
    made->ran = ran_of(object(graph.id));
    if (made->ran)
        ++made->ran->by[static_cast<std::size_t>(lean::Way::NotPacked)];
}

std::int32_t GraphRunner::run(program::BehaviorId behavior, float) {
    Instance* const made = driver_.instance(behavior);
    own::Node* const node = made ? made->root : engine_.scripts.nodes.kept(behavior);
    if (!node)
        return CKBR_OK;
    if (!made && !host_.is_graph(*node)) {  // one that has an instance is a graph
        ++ck_.m_Stats.BuildingBlockExecuted;
        return execute(target(*node));
    }
    const std::int32_t result = driver_.execute(*node, made);
    if (!made && !ran_.empty() && engine_.scripts.nodes.find(behavior) == node)  // it may have destroyed itself
        ran_on_the_spot(*node);
    if (!node->bits.active.on())
        if (const program::Behavior* const b = engine_.scripts.module.behavior(behavior); b && b->flags & bf::Script)
            sleep_in_scene(ck_, object(behavior));
    count();
#ifdef RECK2_BEHAVIOR_DEBUG
    // Nested calls may still have outputs open in the enclosing kernel.
    if (verify_every_ && !driver_.executing() && ++since_check_ == verify_every_) {
        since_check_ = 0;
        ++link_checks_;
        link_differences_ += kernels_->stale().size();
    }
#endif
    return result;
}

// The driver counts what runs, the statistics have it after every Execute from outside.
void GraphRunner::count() {
    const lean::Calls& calls = driver_.calls();
    const std::uint64_t graphs = driver_.executes() - told_graphs_;
    const std::uint64_t blocks = calls.kernels + calls.ordinary - told_blocks_;
    const std::uint64_t outside = 1;  // CKBehavior::Execute has counted itself
    ck_.m_Stats.BehaviorsExecuted += static_cast<int>(graphs + blocks - outside);
    ck_.m_Stats.BuildingBlockExecuted += static_cast<int>(blocks);
    told_graphs_ += graphs;
    told_blocks_ += blocks;
}

void GraphRunner::touched(program::BehaviorId behavior) {
    if (in_kernel_ || !driver_.called(behavior))  // a block at its own state, which is nearly always
        driver_.touched(engine_.scripts.nodes.find(behavior), nullptr);
}

void GraphRunner::at_rest(std::vector<program::BehaviorId>& scripts) const {
    driver_.each_at_rest([&](program::BehaviorId script) { scripts.push_back(script); });
}

void GraphRunner::put_to_rest(std::span<const program::BehaviorId> scripts) {
    for (const program::BehaviorId script : scripts)
        driver_.put_to_rest(script);
}

void GraphRunner::freed(program::Ref entry) {
    const own::Nodes& nodes = engine_.scripts.nodes;
    const auto gone = [this](const void* state) {
        if (state)
            driver_.changed(state);
    };
    gone(nodes.find(program::BehaviorId{entry.index, entry.generation}));
    gone(nodes.find(program::IoId{entry.index, entry.generation}));
    gone(nodes.find(program::LinkId{entry.index, entry.generation}));
}

// ---- the scripts that sleep

namespace {

template <typename F>
void each_active(const own::Node& graph, const F& f) {
    graph.active_words([&](std::uint32_t w) {
        for (auto bits = graph.masks[w].active; bits; bits &= bits - 1) {
            const auto n = static_cast<unsigned>(std::countr_zero(bits));
            f(w * own::ChildMasks::Children + n);
        }
    });
}

}  // namespace

// One rule for printed code, bodies and generic code: they leave the same records.
bool GraphRunner::waits(program::BehaviorId script, own::Waiting& waiting) {
    Instance* const made = driver_.instance(script);
    if (!made || made->shared)
        return false;
    const auto& graph = *made->root;
    if ((graph.masks->active & made->root_busy) || !graph.bits.active.on() ||
        !rests(*made, 0, waiting) || !driver_.at_rest(*made))
        return false;
    if (!waiting.message)
        return true;
    CKBehavior* const root = object(script);
    CKBeObject* const owner = root ? root->GetOwner() : nullptr;
    return owner && owner->GetLastFrameMessageCount() == 0 && !heard_elsewhere(*made, 0, owner);
}

bool GraphRunner::rests(const Instance& script, std::uint32_t procedure, own::Waiting& waiting) const {
    const lean::Outline::Graph& outline = script.compiled->outline.graphs[procedure];
    const own::Node& graph = *script.records.behaviors[outline.behavior];
    if (own::OwnHost::any_input(graph, script.wide))
        return false;

    // The caller checked word zero for busy children. Test the others as whole words too.
    const auto resting = [&](std::uint32_t word, const lean::Resting& by) {
        for (auto bits = graph.masks[word].active; bits; bits &= bits - 1) {
            const auto n = word * own::ChildMasks::Children + static_cast<unsigned>(std::countr_zero(bits));
            const auto& child = outline.children[n];
            const auto bit = own::SparseSet::bit(n);
            const auto& block = *script.records.behaviors[child.behavior];
            if ((by.graphs & bit) != 0) {
                const auto& sub = script.compiled->outline.graphs[child.procedure];
                if ((block.masks->active & sub.first.busy) || !rests(script, child.procedure, waiting))
                    return false;
                continue;
            }
            if (own::OwnHost::any_input(block, script.wide))
                return false;
            if ((by.message & bit) != 0) {
                waiting.message = true;
                continue;
            }
            const lean::Source::Function& function = script.compiled->source.behaviors[child.behavior].function;
            if (!countdown_ || countdown_->guid != function.prototype || countdown_->version != function.version)
                countdown_ = lean::block_row(function.prototype, function.version);
            const auto counter = static_cast<std::size_t>(countdown_->counter);
            const std::vector<program::ParamId>& locals = engine_.scripts.module.behavior(block.id)->local_params;
            const own::ParamValue* const value = counter < locals.size() ? engine_.scripts.nodes.value(locals[counter]) : nullptr;
            std::int32_t left = 0;
            if (value && !engine_.scripts.nodes.wired(locals[counter]) && value->size == static_cast<std::int32_t>(sizeof left))
                std::memcpy(&left, value->data(), sizeof left);
            if (left <= 1)
                return false;
            waiting.count({locals[counter], {}}, static_cast<std::uint64_t>(left));
        }
        return true;
    };
    if (!resting(0, outline.first))
        return false;
    bool all = true;
    bool any = graph.masks->active || graph.masks->waiting;
    if (!outline.more.empty()) {
        graph.active_words([&](std::uint32_t w) {
            if (w != 0 && all) {
                const auto& by = outline.more[w - 1];
                all = !(graph.masks[w].active & by.busy) && resting(w, by);
            }
        });
        if (!all)
            return false;
        any = own::OwnHost::any_child(graph);
    }

    // Almost all lists have no pending links. Look up individual countdowns only on a hit.
    if (!own::OwnHost::any_delayed(graph))
        return any;
    graph.each_delay([&](std::uint32_t i) {
        const own::Countdown& down = *graph.countdown(i);
        if (down.left <= 1)
            all = false;
        else
            waiting.count({{}, graph.links[i]}, static_cast<std::uint64_t>(down.left));
    });
    return all;
}

// Whether a block of it that waits for a message is another object's: the delivery to that would not wake the script.
bool GraphRunner::heard_elsewhere(const Instance& script, std::uint32_t procedure, const CKBeObject* owner) const {
    const lean::Outline::Graph& outline = script.compiled->outline.graphs[procedure];
    const std::vector<lean::Outline::Child>& children = outline.children;
    const own::Node& graph = *script.records.behaviors[outline.behavior];
    bool other = false;
    each_active(graph, [&](std::uint32_t n) {
        const auto& by = outline.resting(n);
        if (!((by.message | by.graphs) & own::SparseSet::bit(n)))
            return;
        if (children[n].procedure != lean::None) {
            other = other || heard_elsewhere(script, children[n].procedure, owner);
        } else {
            CKBehavior* const block = object(script.records.behaviors[children[n].behavior]->id);
            other = other || !block || block->GetOwner() != owner;
        }
    });
    return other;
}

void GraphRunner::slept(program::BehaviorId script, std::uint64_t turns) {
    slept_ += turns;
    if (const Instance* const made = driver_.instance(script); made && made->ran)
        made->ran->slept += turns;
}

// ---- the blocks

CKBehavior* GraphRunner::object(program::BehaviorId behavior) const {
    return own::object<CKBehavior>(engine_, behavior);
}

own::BlockCalls::Target GraphRunner::target(own::Node& block) {
    CKBehavior* const b = object(block.id);
    if (!b)
        return {&block};
    if (const Pass* const pass = pass_of(b))
        return {&block, b, reinterpret_cast<const void*>(pass->by.function),
                kernels_ && pass->by_kernel ? &kernels_->link(b, pass->by.function) : nullptr};
    return {&block, b, reinterpret_cast<const void*>(b->GetFunction()), kernels_ ? &kernels_->link(b) : nullptr};
}

int GraphRunner::execute(const Target& block) {
    auto* const b = static_cast<CKBehavior*>(block.object);
    auto function = reinterpret_cast<CKBEHAVIORFCT>(const_cast<void*>(block.function));
    if (!b || !function)
        return CKBR_GENERICERROR;
    // Its table, for the members it calls. The block is asked whether it has one, because its words are needed anyway.
    // One that no body calls by its kernel can have it all the same: the same source over the views.
    if (block.kernel && !Access::link(*b))
        kernels_->ready(*static_cast<Kernels::Linked*>(block.kernel));
    // Not while its kernel runs already: that call collects the outputs as bits, and whoever executes the block
    // from inside it looks for them in the ports.
    // Nor for a pass's function that has no kernel: the block may have a table from before that was in its place.
    if (const CKBlockLink* const link = block.kernel ? Access::link(*b) : nullptr; link && link->kernel && !link->opened) {
        function = link->kernel;
#ifdef RECK2_BEHAVIOR_DEBUG
        ++ordinary_kernels_;
#endif
    }
    engine_.scripts.nodes.reach(engine_.scripts.module, *block.node);
    manager_.m_CurrentBehavior = b;
    ck_.m_BehaviorContext.Behavior = b;
    int result = CKBR_OK;
    if (ck_.m_ProfilingEnabled) {
        VxTimeProfiler time;
        result = guarded(function, *b, ck_.m_BehaviorContext);
        ck_.m_Stats.BehaviorCodeExecution += time.Current();
    } else {
        result = guarded(function, *b, ck_.m_BehaviorContext);
    }
    if (!(result & CKBR_ACTIVATENEXTFRAME))
        block.node->bits.set_active(false);
    return result;
}

bool GraphRunner::run_kernel(const Target& block, lean::KernelResult& result) {
    manager_.m_CurrentBehavior = static_cast<CKBehavior*>(block.object);
    const bool outer = std::exchange(in_kernel_, true);
    const bool done = block.kernel && kernels_->ready(*static_cast<Kernels::Linked*>(block.kernel));
    if (done) {
        engine_.scripts.nodes.reach(engine_.scripts.module, *block.node);
        static_cast<view::CKBehavior*>(static_cast<CKBehavior*>(block.object))->Run(result);
    }
    in_kernel_ = outer;
    return done;
}

void GraphRunner::looped(const own::Node& graph) {
    CKBehavior* const b = object(graph.id);
    if (!b)
        return;
    const auto name = [](CKObject* o) { return o && o->GetName() ? o->GetName() : "?"; };
    char text[512];
    std::snprintf(text, sizeof text, "ERROR : Infinite Loop Detected. Object %s : In Behavior %s:", name(b->GetOwner()), name(b));
    ck_.OutputToConsole(text, TRUE);
}

void GraphRunner::made([[maybe_unused]] std::chrono::nanoseconds time) {
#ifdef RECK2_SCRIPT_PROFILE
    if (CKScriptProfile* const profile = ck_.GetScriptProfile())
        profile->Compiled(std::chrono::duration<double, std::milli>(time).count());
#endif
}

const char* GraphRunner::function_name(std::uint32_t number) const {
    const own::Engine::Function function = engine_.function(number);
    const auto at = std::find_if(all_.begin(), all_.end(), [&](const Kernel& k) {
        return function && reinterpret_cast<own::Engine::Function>(k.own) == function;
    });
    return at == all_.end() ? nullptr : at->name;
}

// ---- counting

#ifdef RECK2_SCRIPT_PROFILE
namespace {

class CountingRunner final : public GraphRunner {
public:
    CountingRunner(CKContext& context, const std::vector<Kernel>& all, bool use, CKScriptProfile& profile)
        : GraphRunner(context, all, use), profile_(profile) {}

    std::int32_t run(program::BehaviorId behavior, float delta) override {
        ran(object(behavior));
        return GraphRunner::run(behavior, delta);
    }
    void call(const Target& block) override {
        ran(static_cast<CKBehavior*>(block.object));
        GraphRunner::call(block);
    }
    bool run_kernel(const Target& block, lean::KernelResult& result) override {
        if (!has_kernel(block))
            return false;  // it is called then
        ran(static_cast<CKBehavior*>(block.object));
        return GraphRunner::run_kernel(block, result);
    }
    bool enter(const own::Node& graph) override {
        ran(object(graph.id));
        return true;
    }
    void visited(CKBehavior* behavior) override { ran(behavior); }
    // What waited in a script that slept would have run as often.
    void slept(program::BehaviorId script, std::uint64_t turns) override {
        GraphRunner::slept(script, turns);
        if (const Instance* const made = driver().instance(script)) {
            ran(object(script), turns);
            slept(*made, 0, turns);
        }
    }

    bool counted() const override { return true; }

private:
    void ran(CKBehavior* b, std::uint64_t times = 1) {
        for (; b && times != 0; --times)
            profile_.Ran(b);
    }
    void slept(const Instance& script, std::uint32_t procedure, std::uint64_t turns) {
        const lean::Outline::Graph& outline = script.compiled->outline.graphs[procedure];
        const own::Node& graph = *script.records.behaviors[outline.behavior];
        each_active(graph, [&](std::size_t n) {
            const lean::Outline::Child& child = outline.children[n];
            ran(object(script.records.behaviors[child.behavior]->id), turns);
            if (child.procedure != lean::None)
                slept(script, child.procedure, turns);
        });
    }

    CKScriptProfile& profile_;
};

}  // namespace
#endif

std::unique_ptr<GraphRunner> make_runner(CKContext& context, const std::vector<Kernel>& all, bool use_kernels) {
#ifdef RECK2_SCRIPT_PROFILE
    if (CKScriptProfile* const profile = context.GetScriptProfile(); profile && profile->PerBehavior)
        return std::make_unique<CountingRunner>(context, all, use_kernels, *profile);
#endif
    return std::make_unique<GraphRunner>(context, all, use_kernels);
}

}  // namespace reck2::blocks
