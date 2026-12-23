// What a call costs: the block's own function through CK's interface, its
// kernel through the link, each with and without CKBehavior::Execute around
// it. Nanoseconds, the least of many short runs, on one core.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <limits>

#include "ParameterOperationTypes.h"
#include "cases.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

namespace block_check {

namespace {

using reck2::blocks::Kernel;

constexpr int kCalls = 500;
constexpr int kRuns = 400;

void hold_one_core() {
#ifdef _WIN32
    SetThreadAffinityMask(GetCurrentThread(), DWORD_PTR{1} << 4);
    SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
#endif
}

template <class F>
double nanoseconds(F&& call) {
    double least = std::numeric_limits<double>::max();
    for (int run = 0; run < kRuns; ++run) {
        const auto from = std::chrono::steady_clock::now();
        for (int i = 0; i < kCalls; ++i)
            call();
        const std::chrono::duration<double, std::nano> spent = std::chrono::steady_clock::now() - from;
        least = std::min(least, spent.count() / kCalls);
    }
    return least;
}

int nothing(const CKBehaviorContext&) { return CKBR_OK; }

// One block, called over and over with the same inputs and the same state of
// its own.
class Bench {
public:
    explicit Bench(World& world) : block_(world.block()), link_(reck2::blocks::link_block(block_)) {
        context_ = world.context()->m_BehaviorContext;
        context_.Behavior = block_;
        context_.DeltaTime = 1000.0f / 66.0f;
        for (std::uint32_t i = 0; i < link_->outputs + link_->locals; ++i)
            state_.insert(state_.end(), bytes(i), bytes(i) + link_->output[i].size);
    }
    // through: CKBehavior::Execute, or the bare function.
    double cost(CKBEHAVIORFCT function, bool linked, bool through, bool input) {
        block_->SetFunction(function);
        block_->SetBlockLink(linked ? link_.get() : nullptr);
        CKDWORD* const in = link_->in_ports ? link_->in_port[0] : &spare_;
        const auto prepare = [&] {
            const unsigned char* from = state_.data();
            for (std::uint32_t i = 0; i < link_->outputs + link_->locals; ++i) {
                std::memcpy(bytes(i), from, link_->output[i].size);
                from += link_->output[i].size;
            }
            for (std::uint32_t i = 0; i < link_->out_ports; ++i)
                *link_->out_port[i] &= ~static_cast<CKDWORD>(CK_BEHAVIORIO_ACTIVE);
            if (input)
                *in |= CK_BEHAVIORIO_ACTIVE;
        };
        const volatile CKBEHAVIORFCT direct = function;
        const double spent = through ? nanoseconds([&] { prepare(); block_->Execute(context_.DeltaTime); })
                                     : nanoseconds([&] { prepare(); direct(context_); });
        block_->SetBlockLink(nullptr);
        return spent;
    }

private:
    // The outputs' values and behind them the locals'.
    unsigned char* bytes(std::uint32_t i) const { return static_cast<unsigned char*>(link_->output[i].data); }

    CKBehavior* block_;
    std::unique_ptr<reck2::blocks::Link> link_;
    CKBehaviorContext context_;
    CKDWORD spare_ = 0;
    std::vector<unsigned char> state_;
};

// What the parts of the interface cost, through CK and through a view. As in a
// block, the compiler does not know the block.
template <class Behavior>
void parts(const char* title, Behavior* volatile block) {
    float f = 1.5f;
    int n = 0;
    volatile int sink = 0;
    Behavior* const b = block;
    const double loop = nanoseconds([&] { sink = sink + 1; });
    const auto print = [&](const char* what, double ns) { std::printf("part\t%s\t%s\t%.1f\n", title, what, std::max(0.0, ns - loop)); };
    print("read an input", nanoseconds([&] { b->GetInputParameterValue(1, &f); sink = sink + 1; }));
    print("write an output, no destination", nanoseconds([&] { b->SetOutputParameterValue(0, &f); sink = sink + 1; }));
    print("write an output, one destination", nanoseconds([&] { b->SetOutputParameterValue(1, &f); sink = sink + 1; }));
    print("write an output, two destinations", nanoseconds([&] { b->SetOutputParameterValue(2, &f); sink = sink + 1; }));
    print("read a local", nanoseconds([&] { b->GetLocalParameterValue(0, &n); sink = sink + 1; }));
    print("write a local", nanoseconds([&] { b->SetLocalParameterValue(0, &n); sink = sink + 1; }));
    print("ask an input port", nanoseconds([&] { sink = sink + b->IsInputActive(0); }));
    print("set an output port", nanoseconds([&] { b->ActivateOutput(0); sink = sink + 1; }));
    print("read an object", nanoseconds([&] { sink = sink + (b->GetInputParameterObject(2) != nullptr); }));
}

void connect(World& world, int output, int destinations) {
    char name[] = "To";
    CKParameterOut* out = world.block()->GetOutputParameter(output);
    out->RemoveAllDestinations();
    while (destinations-- > 0)
        out->AddDestination(world.script()->CreateLocalParameter(name, out->GetGUID()), FALSE);
}

// What a block needs to do its usual work.
void add_floats(World& world, Random&) {
    CKBehavior* block = world.block();
    const CKGUID add = CKOGUID_ADDITION;
    block->SetLocalParameterValue(1, &add.d1);
    block->SetLocalParameterValue(2, &add.d2);
    block->CallCallbackFunction(CKM_BEHAVIORLOAD);
}
void compare_floats(World& world, Random&) {
    world.block()->GetInputParameter(1)->SetGUID(CKPGUID_FLOAT);
    world.block()->GetInputParameter(2)->SetGUID(CKPGUID_FLOAT);
}
void wait_long(CKBehavior* block) {
    int frames = 1000;
    block->SetLocalParameterValue(1, &frames);
}

const struct {
    const char* file;
    const char* what;
    void (*prepare)(World&, Random&);
    void (*state)(CKBehavior*) = nullptr;
} kUsual[] = {
    {"Logics/Behaviors/DoOp.cpp", "float + float", add_floats},
    {"Logics/Behaviors/Test.cpp", "two floats", compare_floats},
    {"TT_Toolbox_RT/Behaviors/ScaleableProximity.cpp", "counting down", nullptr, wait_long},
    {"TT_Toolbox_RT/Behaviors/ScaleableProximity.cpp", "measuring", nullptr},
};

void measure(World& world, const std::vector<Kernel>& kernels, const Kernel& k, const char* what, void (*prepare)(World&, Random&),
             void (*state)(CKBehavior*)) {
    Random random(7);
    if (!world.build(k.guid, prepare, true, random))
        return;
    for (int i = 0; i < world.block()->GetOutputParameterCount(); ++i)
        connect(world, i, 1);
    if (state)
        state(world.block());
    const Kernel* installed = reck2::blocks::kernel_of(kernels, world.block());
    if (!installed)
        return;
    Bench bench(world);
    const auto kernel = reinterpret_cast<CKBEHAVIORFCT>(installed->function);
    for (const bool input : {true, false})
        std::printf("block\t%s%s%s\t%s\t%.1f\t%.1f\t%.1f\t%.1f\t%.1f\t%.1f\n", CKGetObjectDeclarationFromGuid(k.guid)->GetName(),
                    *what ? ", " : "", what, input ? "on" : "off", bench.cost(nothing, false, false, input),
                    bench.cost(nothing, false, true, input), bench.cost(installed->own, false, false, input),
                    bench.cost(installed->own, false, true, input), bench.cost(kernel, true, false, input),
                    bench.cost(kernel, true, true, input));
    std::fflush(stdout);
}

}  // namespace

int cost(const std::vector<Kernel>& kernels, const std::string& which, int render_engine) {
    hold_one_core();
    World world(render_engine);
    if (which.empty()) {
        Random random(7);
        world.build(CKGUID(0xfff45680, 0xaa512a39), nullptr, true, random);  // Linear Progression
        for (const int output : {0, 1, 2})
            connect(world, output, output);
        const auto link = reck2::blocks::link_block(world.block());
        parts("CK2", world.block());
        world.block()->SetBlockLink(link.get());
        parts("view", static_cast<reck2::blocks::view::CKBehavior*>(world.block()));
        world.block()->SetBlockLink(nullptr);
    }
    // Every output with one destination, every input fed by a parameter of the
    // script. "input": whether the first input port is active.
    std::printf("block\tname\tinput\tnothing, bare\tnothing, Execute\town, bare\town, Execute\tkernel, bare\tkernel, Execute\n");
    const Kernel* last = nullptr;
    for (const Kernel& k : kernels) {
        if (!reck2::blocks::row_of(k) || (!which.empty() && !std::strstr(k.source, which.c_str())) ||
            (last && last->guid == k.guid))
            continue;
        last = &k;
        bool named = false;
        for (const auto& u : kUsual)
            if (std::strcmp(u.file, k.source) == 0) {
                named = true;
                measure(world, kernels, k, u.what, u.prepare, u.state);
            }
        if (!named)
            measure(world, kernels, k, "", nullptr, nullptr);
    }
    return 0;
}

}  // namespace block_check
