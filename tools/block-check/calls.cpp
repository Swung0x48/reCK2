// What runs a kernel (blocks::Kernels) with blocks made up to be awkward: each is one
// source, compiled once against the script classes and once against the views, as a
// building block and its kernel are. After the call the objects must hold the
// same in both worlds.

#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <string>

#include "CKAll.h"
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

// A block changes its own wiring, and so loses its table: an input reads from the local now.
void rewire(CKBehavior* block) {
    block->GetInputParameter(0)->SetDirectSource(block->GetLocalParameter(0));
}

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
int loses_table(const Context& c) {
    auto* const b = c.Behavior;
    b->ActivateOutput(0);
    b->ActivateOutput(1);
    rewire(b);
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

using reck2::blocks::Kernel;
using reck2::blocks::Kernels;
using reck2::blocks::view::BlockFunction;
using ViewContext = reck2::blocks::view::CKBehaviorContext;

const struct {
    const char* name;
    CKBEHAVIORFCT own;
    BlockFunction kernel;
} kBlocks[] = {
    {"its own ports", own_ports<CKBehaviorContext>, own_ports<ViewContext>},
    {"another block's ports", others_ports<CKBehaviorContext>, others_ports<ViewContext>},
    {"it loses its table", loses_table<CKBehaviorContext>, loses_table<ViewContext>},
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
            b->CreateInputParameter(name, CKPGUID_INT);
        }
        blocks_[0]->SetFunction(function);
        blocks_[0]->ModifyFlags(CKBEHAVIOR_ACTIVE, 0);
        blocks_[0]->ActivateInput(0);
        blocks_[0]->ActivateOutput(2);  // open before the call
    }
    Scene(const Scene&) = delete;
    CKBehavior* block() const { return blocks_[0]; }
    CKBehavior* other() const { return blocks_[1]; }

    // Every word of the ports, the flags and the numbers.
    std::string state() const {
        std::string out;
        for (CKBehavior* b : blocks_) {
            int number = 0;
            b->GetLocalParameterValue(b->GetLocalParameterCount() - 1, &number);
            out += " " + std::to_string(number) + " flags " + std::to_string(b->GetFlags());
            for (int i = 0; i < b->GetInputCount(); ++i)
                out += " i" + std::to_string(b->GetInput(i)->GetObjectFlags());
            for (int i = 0; i < b->GetOutputCount(); ++i)
                out += " o" + std::to_string(b->GetOutput(i)->GetObjectFlags());
        }
        return out;
    }

private:
    CKContext* context_;
    CKBehavior* blocks_[2] = {};
};

int report(const char* what, bool good) {
    std::printf("%s\t%s\n", good ? "equal" : "DIFFERENT", what);
    std::fflush(stdout);
    return good ? 0 : 1;
}

}  // namespace

int check_calls(const std::vector<Kernel>& kernels, int render_engine) {
    World a(render_engine), b(render_engine);
    reck2::own::Scripts& scripts = scripts_of(b.context());
    const auto nop = std::find_if(kernels.begin(), kernels.end(), [](const Kernel& k) { return k.guid == kNop; });
    int failed = 0;
    for (const auto& made_up : kBlocks)
        for (const bool other_linked : {false, true})
            for (const char* then : {"left open", "taken"}) {
                Scene own(a, made_up.own), ours(b, made_up.own);
                Kernel kernel = *nop;  // its row, another function
                kernel.own = made_up.own;
                kernel.function = made_up.kernel;
                const Kernel others = {nop->guid, nop->version, nullptr, nop->own, nop->function, nop->source};
                Kernels run(scripts.module, scripts.nodes, {kernel, others});
                reck2::lean::KernelResult result;
                if (other_linked) {  // it has a table, and one call behind it in which nothing happened
                    run.run(run.link(ours.other()), result);
                    call(own.other());
                    Kernels::leave_open(ours.other(), result.opened);
                }
                const bool again = (call(own.block()) & CKBR_ACTIVATENEXTFRAME) != 0;
                const bool ran = run.run(run.link(ours.block()), result);
                if (*then == 'l') {
                    Kernels::leave_open(ours.block(), result.opened);
                } else {
                    close_outputs(own.block());
                    close_outputs(ours.block());  // the one that was open before
                }
                const std::string want = own.state(), got = ours.state();
                const bool good = ran && result.again == again && want == got && run.stale().empty();
                failed += report((std::string(made_up.name) + (other_linked ? ", the other linked, " : ", ") + then).c_str(), good);
                if (!good)
                    std::printf("  own     %s\n  kernel  %s\n", want.c_str(), got.c_str());
            }

    // What gets no kernel, and so an ordinary call.
    const auto older = std::find_if(kernels.begin(), kernels.end(), [](const Kernel& k) { return k.name && std::string(k.name) == "Sequencer"; });
    failed += report("a function of the source that its row does not name: none", !reck2::blocks::row_of(*older));
    Scene scene(b, nop->own);
    Kernels run(scripts.module, scripts.nodes, kernels);
    const auto runs = [&] {
        reck2::lean::KernelResult result;
        return run.run(run.link(scene.block()), result);
    };
    failed += report("the block's own function: a kernel", runs());
    scene.block()->SetFunction(own_ports<CKBehaviorContext>);
    failed += report("a host's function: none", !runs());
    scene.block()->SetFunction(nop->own);
    failed += report("its own again: a kernel", runs());
    char name[] = "Port";
    while (scene.block()->GetOutputCount() <= reck2::lean::KernelOutputs)
        scene.block()->CreateOutput(name);
    failed += report("more outputs than bits: none", !runs());
    return failed ? 1 : 0;
}

}  // namespace block_check
