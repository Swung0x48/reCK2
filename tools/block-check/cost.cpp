// What a call costs: the block as CK's graph runs it (CKBehavior::Execute and
// the scan of its outputs) against its kernel run by the instruction
// (lean::KernelCall), which hands the opened outputs over. Nanoseconds, the
// least of many short runs taken in turn, on one core.

#include <algorithm>
#include <array>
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

constexpr int kCalls = 200;
constexpr int kRuns = 600;

void hold_one_core() {
#ifdef _WIN32
    SetThreadAffinityMask(GetCurrentThread(), DWORD_PTR{1} << 4);
    SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
#endif
}

// One short run of each in turn, over and over.
template <class... F>
std::array<double, sizeof...(F)> nanoseconds(F&&... calls) {
    std::array<double, sizeof...(F)> least;
    least.fill(std::numeric_limits<double>::max());
    const auto run = [](auto& call) {
        const auto from = std::chrono::steady_clock::now();
        for (int i = 0; i < kCalls; ++i)
            call();
        const std::chrono::duration<double, std::nano> spent = std::chrono::steady_clock::now() - from;
        return spent.count() / kCalls;
    };
    for (int i = 0; i < kRuns; ++i) {
        std::size_t n = 0;
        ((least[n] = std::min(least[n], run(calls)), ++n), ...);
    }
    return least;
}

// One block, called over and over with the same inputs and the same state of
// its own, each time as if for the first time in a frame.
class Bench {
public:
    Bench(World& world, const std::vector<Kernel>& kernels, std::uint32_t row)
        : block_(world.block()), graph_(world.script()), link_(reck2::blocks::link_block(block_)),
          site_(reck2::blocks::make_site(block_, row, kernels)), manager_(world.context()->GetBehaviorManager()) {
        call_.b = row;
        block_->SetBlockLink(link_.get());
        for (std::uint32_t i = 0; i < link_->outputs + link_->locals; ++i)
            state_.insert(state_.end(), bytes(i), bytes(i) + link_->output[i].size);
    }
    ~Bench() { block_->SetBlockLink(nullptr); }

    // CK, the instruction, the instruction and what it owes; without what
    // sets the next call up. input: the first input port is active.
    std::array<double, 3> cost(bool input) {
        CKDWORD* const in = link_->in_ports ? link_->in_port[0] : &spare_;
        const auto prepare = [&] {
            const unsigned char* from = state_.data();
            for (std::uint32_t i = 0; i < link_->outputs + link_->locals; ++i) {
                std::memcpy(bytes(i), from, link_->output[i].size);
                from += link_->output[i].size;
            }
            block_->ModifyFlags(0, CKBEHAVIOR_EXECUTEDLASTFRAME);
            manager_->m_Behaviors.Resize(0);
            if (input)
                *in |= CK_BEHAVIORIO_ACTIVE;
        };
        const float delta = 1000.0f / 66.0f;
        const auto least = nanoseconds(prepare,
            [&] { prepare(); block_->Execute(delta); scan_outputs(graph_, block_); },
            [&] { prepare(); opened_ = opened_ + call(); },
            [&] { prepare(); opened_ = opened_ + call(); reck2::blocks::repay(site_, 1); });
        return {least[1] - least[0], least[2] - least[0], least[3] - least[0]};
    }
    // The outputs a call opens.
    int opened(bool input) {
        if (input)
            *link_->in_port[0] |= CK_BEHAVIORIO_ACTIVE;
        block_->Execute(1000.0f / 66.0f);
        int n = 0;
        for (std::uint32_t i = 0; i < link_->out_ports; ++i)
            n += (*link_->out_port[i] & CK_BEHAVIORIO_ACTIVE) != 0;
        scan_outputs(graph_, block_);
        return n;
    }

private:
    std::uint64_t call() {
        reck2::lean::KernelResult result;
        reck2::blocks::run(call_, {&site_, 1}, {&result, 1});
        return result.opened + result.again;
    }
    // The outputs' values and behind them the locals'.
    unsigned char* bytes(std::uint32_t i) const { return static_cast<unsigned char*>(link_->output[i].data); }

    CKBehavior* block_;
    CKBehavior* graph_;
    std::unique_ptr<reck2::blocks::Link> link_;
    reck2::blocks::Site site_;
    CKBehaviorManager* manager_;
    reck2::lean::KernelCall call_{};
    volatile std::uint64_t opened_ = 0;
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
    const double loop = nanoseconds([&] { sink = sink + 1; })[0];
    const auto print = [&](const char* what, std::array<double, 1> ns) { std::printf("part\t%s\t%s\t%.1f\n", title, what, std::max(0.0, ns[0] - loop)); };
    print("read an input", nanoseconds([&] { b->GetInputParameterValue(1, &f); sink = sink + 1; }));
    print("write an output, no destination", nanoseconds([&] { b->SetOutputParameterValue(0, &f); sink = sink + 1; }));
    print("write an output, one destination", nanoseconds([&] { b->SetOutputParameterValue(1, &f); sink = sink + 1; }));
    print("write an output, two destinations", nanoseconds([&] { b->SetOutputParameterValue(2, &f); sink = sink + 1; }));
    print("read a local", nanoseconds([&] { b->GetLocalParameterValue(0, &n); sink = sink + 1; }));
    print("write a local", nanoseconds([&] { b->SetLocalParameterValue(0, &n); sink = sink + 1; }));
    print("ask an input port", nanoseconds([&] { sink = sink + b->IsInputActive(0); }));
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
    const reck2::lean::BlockRow* row = reck2::blocks::row_of(k);
    Bench bench(world, kernels, static_cast<std::uint32_t>(row - reck2::lean::block_table().data()));
    for (const bool input : {true, false}) {
        const auto ns = bench.cost(input);
        std::printf("block\t%s%s%s\t%s\t%d\t%d\t%.1f\t%.1f\t%.1f\n", row->name, *what ? ", " : "", what, input ? "on" : "off",
                    bench.opened(input), world.block()->GetOutputCount(), ns[0], ns[1], ns[2]);
    }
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
    // Every output parameter with one destination, every input fed by a
    // parameter of the script. "input": whether the first input port is active.
    std::printf("block\tname\tinput\topened\tof\tCK\tcall\tcall and owed\n");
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
