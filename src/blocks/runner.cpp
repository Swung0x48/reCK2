#include "reck2/blocks/runner.hpp"

#include <algorithm>
#include <cstdio>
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
    engine_.scripts.module.watch(*this);
    engine_.runner = this;
}

GraphRunner::~GraphRunner() {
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
        if (const program::Behavior* const b = m.behavior(root); b && b->flags & bf::Script)
            driver_.added(root);
    if (!printed_)
        return driver_.prepare();
    driver_.prepare([this](Instance& script) {
        const auto start = std::chrono::steady_clock::now();
        printed_->give(script);
        made(std::chrono::steady_clock::now() - start);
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
    own::Node* const node = engine_.scripts.nodes.find(behavior);
    if (!node)
        return CKBR_OK;
    Instance* const made = driver_.instance(behavior);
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

// ---- the blocks

CKBehavior* GraphRunner::object(program::BehaviorId behavior) const {
    return own::object<CKBehavior>(engine_, behavior);
}

own::BlockCalls::Target GraphRunner::target(own::Node& block) {
    CKBehavior* const b = object(block.id);
    if (!b)
        return {&block};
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
    if (const CKBlockLink* const link = Access::link(*b); link && link->kernel && !link->opened)
        function = link->kernel;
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
        block.node->bits.active.set(false);
    return result;
}

bool GraphRunner::run_kernel(const Target& block, lean::KernelResult& result) {
    manager_.m_CurrentBehavior = static_cast<CKBehavior*>(block.object);
    const bool outer = std::exchange(in_kernel_, true);
    const bool done = block.kernel && kernels_->ready(*static_cast<Kernels::Linked*>(block.kernel));
    if (done)
        static_cast<view::CKBehavior*>(static_cast<CKBehavior*>(block.object))->Run(result);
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

    bool counted() const override { return true; }

private:
    void ran(CKBehavior* b) {
        if (b)
            profile_.Ran(b);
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
