// The instruction (blocks::run) with blocks made up to be awkward: each is one
// source, compiled once against CK's classes and once against the views, as a
// building block and its kernel are. After the call CK's objects must hold the
// same in both worlds.

#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <string>

#include "CKAll.h"
#include "CKScriptListener.h"
#include "cases.hpp"

namespace block_check {

namespace {

// The other behaviour a block reaches for: the scene's other block of four
// outputs. The script keeps its behaviours in an order of its own.
template <class Context>
auto* neighbour(const Context& c) {
    auto* const script = c.Behavior->GetParent();
    for (int i = 0;; ++i)
        if (auto* const b = script->GetSubBehavior(i); b != c.Behavior && b->GetOutputCount() == 4)
            return b;
}

// What patch 0105's listener does when a call changes the wiring.
void lose_link(CKBehavior*) {}
void lose_link(reck2::blocks::view::CKBehavior* block) { reck2::blocks::unlink(block); }

template <class Context>
int own_ports(const Context& c) {
    auto* const b = c.Behavior;
    int seen = b->IsInputActive(0) != 0;
    b->ActivateInput(0, FALSE);
    seen = seen * 2 + (b->IsInputActive(0) != 0);
    b->ActivateInput(1);
    seen = seen * 2 + (b->IsInputActive(1) != 0);
    for (int i = 0; i < 4; ++i)
        seen = seen * 2 + (b->IsOutputActive(i) != 0);
    b->ActivateOutput(0);
    b->ActivateOutput(1);
    b->ActivateOutput(2, FALSE);
    for (int i = 0; i < 4; ++i)
        seen = seen * 2 + (b->IsOutputActive(i) != 0);
    b->ActivateOutput(1, FALSE);
    b->ActivateOutput(b->GetOutputCount());  // there is none
    seen = seen * 2 + (b->IsOutputActive(1) != 0);
    b->SetLocalParameterValue(0, &seen);
    return CKBR_ACTIVATENEXTFRAME;
}

template <class Context>
int others_ports(const Context& c) {
    auto* const other = static_cast<decltype(c.Behavior)>(neighbour(c));
    other->ActivateOutput(1);
    other->ActivateInput(0);
    int seen = (other->IsOutputActive(1) != 0) * 2 + (other->IsInputActive(0) != 0);
    c.Behavior->SetLocalParameterValue(0, &seen);
    c.Behavior->ActivateOutput(1, other->IsOutputActive(0));
    return CKBR_OK;
}

template <class Context>
int loses_link(const Context& c) {
    auto* const b = c.Behavior;
    b->ActivateOutput(0);
    b->ActivateOutput(1);
    lose_link(b);
    int seen = b->IsOutputActive(1) != 0;
    b->ActivateOutput(1, FALSE);
    b->ActivateOutput(3);
    for (int i = 0; i < 4; ++i)
        seen = seen * 2 + (b->IsOutputActive(i) != 0);
    b->SetLocalParameterValue(0, &seen);
    return CKBR_OK;
}

template <class Context>
int throws(const Context& c) {
    c.Behavior->ActivateInput(0, FALSE);
    c.Behavior->ActivateOutput(3);
    throw std::runtime_error("made up");
}

template <class Context>
int crashes(const Context& c) {
    c.Behavior->ActivateOutput(3);
    int* volatile nowhere = nullptr;
    *nowhere = 1;
    return CKBR_ACTIVATENEXTFRAME;
}

using reck2::blocks::view::BlockFunction;
using ViewContext = reck2::blocks::view::CKBehaviorContext;

const struct {
    const char* name;
    CKBEHAVIORFCT own;
    BlockFunction kernel;
} kBlocks[] = {
    {"its own ports", own_ports<CKBehaviorContext>, own_ports<ViewContext>},
    {"another block's ports", others_ports<CKBehaviorContext>, others_ports<ViewContext>},
    {"it loses its link", loses_link<CKBehaviorContext>, loses_link<ViewContext>},
#ifdef _MSC_VER
    {"it throws", throws<CKBehaviorContext>, throws<ViewContext>},
    {"it crashes", crashes<CKBehaviorContext>, crashes<ViewContext>},
#endif
};

const CKGUID kNop(0x302561c4, 0xd282980);

// A script with two blocks of two inputs, four outputs and a number of their
// own.
class Scene {
public:
    Scene(World& world, CKBEHAVIORFCT function) : context_(world.context()) {
        Random random(1);
        world.build(kNop, nullptr, true, random);
        for (CKBehavior*& b : blocks_) {
            char name[] = "Port";
            b = static_cast<CKBehavior*>(context_->CreateObject(CKCID_BEHAVIOR, name));
            b->InitFromGuid(kNop);
            world.script()->AddSubBehavior(b);
            while (b->GetInputCount() < 2)
                b->CreateInput(name);
            while (b->GetOutputCount() < 4)
                b->CreateOutput(name);
            b->CreateLocalParameter(name, CKPGUID_INT);
        }
        blocks_[0]->SetFunction(function);
        blocks_[0]->ModifyFlags(CKBEHAVIOR_ACTIVE, 0);
        blocks_[0]->ActivateInput(0);
        blocks_[0]->ActivateOutput(2);  // open before the call
        blocks_[1]->SetScriptWatcher(&watcher_);
    }
    ~Scene() { blocks_[1]->SetScriptWatcher(nullptr); }
    Scene(const Scene&) = delete;
    CKBehavior* block() const { return blocks_[0]; }
    CKBehavior* other() const { return blocks_[1]; }

    // Every word of the ports, the flags, the numbers, CK's books, and how
    // often patch 0105 said that the other block's part of the script moved.
    std::string state() const {
        const CKStats& stats = context_->m_Stats;
        std::string out = std::to_string(stats.BehaviorsExecuted) + " " + std::to_string(stats.BuildingBlockExecuted) + " ran";
        const XObjectPointerArray& ran = context_->GetBehaviorManager()->m_Behaviors;
        for (CKObject** b = ran.Begin(); b != ran.End(); ++b)
            out += " " + std::to_string((*b)->GetID());
        out += "; told " + std::to_string(watcher_.moved);
        for (CKBehavior* b : blocks_) {
            int number = 0;
            b->GetLocalParameterValue(b->GetLocalParameterCount() - 1, &number);
            out += "; " + std::to_string(number) + " flags " + std::to_string(b->GetFlags());
            for (int i = 0; i < b->GetInputCount(); ++i)
                out += " i" + std::to_string(b->GetInput(i)->GetObjectFlags());
            for (int i = 0; i < b->GetOutputCount(); ++i)
                out += " o" + std::to_string(b->GetOutput(i)->GetObjectFlags());
        }
        return out;
    }

private:
    struct Watcher final : CKScriptWatcher {
        void Moved() override { ++moved; }
        void Read() override {}
        int moved = 0;
    };
    Watcher watcher_;
    CKContext* context_;
    CKBehavior* blocks_[2] = {};
};

int report(const char* what, bool good) {
    std::printf("%s\t%s\n", good ? "equal" : "DIFFERENT", what);
    std::fflush(stdout);
    return good ? 0 : 1;
}

}  // namespace

int check_calls(const std::vector<reck2::blocks::Kernel>& kernels, int render_engine) {
    World a(render_engine), b(render_engine);
    int failed = 0;
    for (const auto& made_up : kBlocks)
        for (const bool other_linked : {false, true})
            for (const char* then : {"left open", "taken", "installed"}) {
                Scene ck(a, made_up.own);
                const bool installed = *then == 'i';  // the kernel in the block's place, run by CK itself
                Scene ours(b, installed ? reinterpret_cast<CKBEHAVIORFCT>(made_up.kernel) : made_up.own);
                const auto link = reck2::blocks::link_block(ours.block());
                const auto link_of_other = reck2::blocks::link_block(ours.other());
                ours.block()->SetBlockLink(link.get());
                ours.other()->SetBlockLink(other_linked ? link_of_other.get() : nullptr);

                int result = 0;
                const int expected = ck.block()->Execute(10.0f);
                if (installed) {
                    result = ours.block()->Execute(10.0f);
                } else {
                    const reck2::blocks::Site site{static_cast<reck2::blocks::view::CKBehavior*>(ours.block()), made_up.kernel};
                    reck2::lean::KernelResult opened;
                    result = reck2::blocks::run({}, {&site, 1}, {&opened, 1});
                    reck2::blocks::repay(site, 1);
                    if (*then == 'l') {
                        reck2::blocks::leave_open(site, opened.opened);
                    } else {
                        scan_outputs(a.script(), ck.block());
                        scan_outputs(b.script(), ours.block());  // the one that was open before
                    }
                }
                const std::string want = ck.state(), got = ours.state();
                const bool good = result == expected && want == got && !link->opened;
                failed += report((std::string(made_up.name) + (other_linked ? ", the other linked, " : ", ") + then).c_str(), good);
                if (!good)
                    std::printf("  CK    %s\n  call  %s\n", want.c_str(), got.c_str());
                ours.block()->SetBlockLink(nullptr);
                ours.other()->SetBlockLink(nullptr);
            }

    // What gets no kernel, and so is called through CK.
    const auto nop = std::find_if(kernels.begin(), kernels.end(), [](const auto& k) { return k.guid == kNop; });
    const auto older = std::find_if(kernels.begin(), kernels.end(), [](const auto& k) { return k.name && std::string(k.name) == "Sequencer"; });
    const auto row = static_cast<std::uint32_t>(reck2::blocks::row_of(*nop) - reck2::lean::block_table().data());
    {
        Scene scene(a, nop->own);
        failed += report("the block's own function: a kernel", reck2::blocks::make_site(scene.block(), row, kernels).kernel != nullptr);
        failed += report("another block's row: none", reck2::blocks::make_site(scene.block(), row + 1, kernels).kernel == nullptr);
        failed += report("a function of the source that its row does not name: none", !reck2::blocks::row_of(*older));
        scene.block()->SetFunction(own_ports<CKBehaviorContext>);
        failed += report("a host's function: none", reck2::blocks::make_site(scene.block(), row, kernels).kernel == nullptr);
        scene.block()->SetFunction(nop->own);
        char name[] = "Port";
        while (scene.block()->GetOutputCount() <= reck2::lean::KernelOutputs)
            scene.block()->CreateOutput(name);
        failed += report("more outputs than bits: none", reck2::blocks::make_site(scene.block(), row, kernels).kernel == nullptr);
    }
    return failed ? 1 : 0;
}

}  // namespace block_check
