// Links (links.hpp) as an engine uses it: what goes on in a level in passing,
// one step at a time, and that its check sees a message that did not come.

#include <cstdio>
#include <memory>

#include "cases.hpp"
#include "reck2/blocks/links.hpp"

namespace block_check {

namespace {

using reck2::blocks::Links;

const CKGUID kNop(0x302561c4, 0xd282980);
const CKGUID kIdentity(0x15151652, 0xaeefffd5);
const CKGUID kLinearProgression(0xfff45680, 0xaa512a39);

char kName[] = "Links";

// The context's listener: hands everything on, but for what it is told to lose.
class Post final : public CKScriptListener {
public:
    Post(CKContext* context, Links& to) : context_(context), before_(context->GetScriptListener()), to_(to) { context->SetScriptListener(this); }
    ~Post() { context_->SetScriptListener(before_); }
    void Prepare() override { to_.Prepare(); }
    void Edited(CKObject* what) override { lose ? void(++lost) : to_.Edited(what); }
    void Relocated(CKParameter* what) override { lose ? void(++lost) : to_.Relocated(what); }
    void Deleted(CKObject* what) override { to_.Deleted(what); }
    void Read() override {}
    void Restored() override { to_.Restored(); }

    bool lose = false;
    int lost = 0;

private:
    CKContext* context_;
    CKScriptListener* before_;
    Links& to_;
};

class Scene {
public:
    Scene(World& world, const std::vector<reck2::blocks::Kernel>& kernels)
        : context_(world.context()), script_(world.script()), links(*context_, kernels, 1), post(context_, links) {
        block = add(kIdentity);
        for (CKParameterLocal*& value : from)
            value = script_->CreateLocalParameter(kName, CKPGUID_INT);
        to = script_->CreateLocalParameter(kName, CKPGUID_INT);
        block->GetInputParameter(0)->SetGUID(CKPGUID_INT);
        block->GetOutputParameter(0)->SetGUID(CKPGUID_INT);
        block->GetInputParameter(0)->SetDirectSource(from[0]);
        block->GetOutputParameter(0)->AddDestination(to, FALSE);
    }
    CKBehavior* add(CKGUID guid) {
        auto* b = static_cast<CKBehavior*>(context_->CreateObject(CKCID_BEHAVIOR, kName));
        b->InitFromGuid(guid);
        script_->AddSubBehavior(b);
        b->CallCallbackFunction(CKM_BEHAVIORCREATE);
        return b;
    }
    // Runs the block: did it copy the value, and by its kernel, or not?
    bool runs(int value, bool by_kernel) {
        const auto calls = links.counts().calls;
        block->ActivateInput(0);
        block->Execute(0.0f);
        int got = 0;
        to->GetValue(&got);
        return got == value && links.counts().calls == calls + by_kernel;
    }

private:
    CKContext* context_;
    CKBehavior* script_;

public:
    Links links;
    Post post;
    CKBehavior* block;
    CKParameterLocal* from[2];
    CKParameterLocal* to;
};

void grow(CKParameter* p, int value) {
    const int big[64] = {value};
    p->SetValue(big, sizeof big);
}

}  // namespace

int check_links(const std::vector<reck2::blocks::Kernel>& kernels, int render_engine) {
    World world(render_engine);
    Random random(1);
    world.build(kNop, nullptr, true, random);
    int failed = 0;
    const auto report = [&](const char* what, bool good) {
        std::printf("%s\t%s\n", good ? "right" : "WRONG", what);
        failed += !good;
    };
    const auto set = [](CKParameter* p, int value) { p->SetValue(&value); };

    Scene s(world, kernels);
    set(s.from[0], 1);
    set(s.from[1], 2);
    report("before the first Prepare: its own function", s.runs(1, false));
    s.links.Prepare();
    report("then: the kernel", s.runs(1, true));
    set(s.from[0], 3);
    report("a new value of the same size: the kernel still", s.runs(3, true));

    grow(s.from[0], 4);
    report("a value grew: its own function until the frame ends", s.runs(4, false));
    s.links.Prepare();
    report("the next frame: the kernel", s.runs(4, true));

    s.block->GetInputParameter(0)->SetDirectSource(s.from[1]);
    report("another source, in the frame the block runs again: its own function", s.runs(2, false));
    s.links.Prepare();
    report("the next frame: the kernel", s.runs(2, true));

    const CKBEHAVIORFCT own = s.block->GetFunction();
    s.block->SetFunction([](const CKBehaviorContext&) -> int { return CKBR_OK; });
    s.links.Prepare();
    report("a function of the host: no kernel", !s.block->GetBlockLink());
    s.block->SetFunction(own);
    s.links.Prepare();
    report("its own again: the kernel", s.runs(2, true));

    CKBehavior* const progression = s.add(kLinearProgression);
    s.links.Prepare();
    report("a block that needs its sources, without: no kernel", !progression->GetBlockLink());
    for (int i = 0; i < progression->GetInputParameterCount(); ++i)
        progression->GetInputParameter(i)->SetDirectSource(world.source(progression->GetInputParameter(i)->GetGUID()));
    s.links.Prepare();
    report("with: the kernel", progression->GetBlockLink() != nullptr);

    s.links.Restored();
    report("a restored state: the kernel still", s.runs(2, true));
    s.links.Edited(nullptr);
    report("anything may have changed: its own function", s.runs(2, false));
    s.links.Prepare();
    report("the next frame: the kernel", s.runs(2, true));

    CKDestroyObject(s.from[0]);
    CKDestroyObject(progression);
    s.links.Prepare();
    report("objects deleted: the others go on", s.runs(2, true));
    report("no difference in any check so far", s.links.counts().checks > 0 && !s.links.counts().differences);

    s.post.lose = true;
    grow(s.from[1], 5);
    s.post.lose = false;
    s.links.Prepare();
    report("Relocated lost: the check finds it", s.post.lost == 1 && s.links.counts().differences == 1);

    s.links.Edited(nullptr);
    s.post.lost = 0;
    s.links.Prepare();
    s.post.lose = true;
    s.block->GetOutputParameter(0)->RemoveDestination(s.to);
    s.post.lose = false;
    s.links.Prepare();
    report("Edited lost: the check finds it", s.post.lost == 1 && s.links.counts().differences == 2);
    s.links.Edited(nullptr);
    return failed ? 1 : 0;
}

}  // namespace block_check
