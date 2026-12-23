// What a call costs: the block as CK's graph runs it (CKBehavior::Execute and
// the scan of its outputs), a function that does nothing in its place, its
// kernel in its place, and its kernel run by the instruction
// (lean::KernelCall), which hands the opened outputs over. Nanoseconds, the
// least of many short runs taken in turn, on one core.

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

#include "ParameterOperationTypes.h"
#include "cases.hpp"
#include "timing.hpp"
#include "x87_kernels.h"

namespace block_check {

namespace {

using reck2::blocks::Kernel;

// One block, called over and over with the same inputs and the same state of
// its own, each time as if for the first time in a frame.
class Bench {
public:
    Bench(World& world, const std::vector<Kernel>& kernels, const Kernel& kernel)
        : block_(world.block()), graph_(world.script()), link_(reck2::blocks::link_block(block_)),
          kernel_(reinterpret_cast<CKBEHAVIORFCT>(kernel.function)), manager_(world.context()->GetBehaviorManager()) {
        if (const reck2::lean::BlockRow* row = reck2::blocks::row_of(kernel)) {
            call_.b = static_cast<std::uint32_t>(row - reck2::lean::block_table().data());
            site_ = reck2::blocks::make_site(block_, call_.b, kernels);
        }
        block_->SetBlockLink(link_.get());
        for (std::uint32_t i = 0; i < link_->outputs + link_->locals; ++i)
            state_.insert(state_.end(), bytes(i), bytes(i) + link_->output[i].size);
    }
    ~Bench() { block_->SetBlockLink(nullptr); }

    // CK, a function that does nothing, the kernel, both called by CK; the
    // instruction, the instruction and what it owes, for a block that has a
    // row with a kernel. Without what sets the next call up. input: the first
    // input port is active.
    std::array<double, 5> cost(bool input) {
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
        const auto by_ck = [&](CKBEHAVIORFCT kernel) {
            return [this, kernel, &prepare] {
                block_->SetBlockLink(link_.get(), kernel);
                prepare();
                block_->Execute(1000.0f / 66.0f);
                scan_outputs(graph_, block_);
            };
        };
        const auto set_up = [&] { block_->SetBlockLink(link_.get()); prepare(); };
        const auto least = nanoseconds(set_up, by_ck(nullptr), by_ck([](const CKBehaviorContext&) -> int { return CKBR_OK; }), by_ck(kernel_),
            [&] { set_up(); if (site_.kernel) opened_ = opened_ + call(); },
            [&] { set_up(); if (site_.kernel) opened_ = opened_ + call(), reck2::blocks::repay(site_, 1); });
        block_->SetBlockLink(link_.get());
        return {least[1] - least[0], least[2] - least[0], least[3] - least[0], least[4] - least[0], least[5] - least[0]};
    }
    bool by_instruction() const { return site_.kernel != nullptr; }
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
    CKBEHAVIORFCT kernel_;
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

// The calls into CK that a block's own work is made of.
void body_parts(World& world) {
    Random random(7);
    CKContext* const context = world.context();
    auto* const a = static_cast<CK3dEntity*>(world.pick(CKCID_3DOBJECT, random));
    auto* const b = static_cast<CK3dEntity*>(world.pick(CKCID_3DOBJECT, random));
    auto* const group = static_cast<CKGroup*>(world.pick(CKCID_GROUP, random));
    while (group->GetObjectCount() < 1)
        group->AddObject(a);
    const CK_ID id = a->GetID();
    VxVector at(1.0f, 2.0f, 3.0f), to;
    volatile int sink = 0;
    const double loop = nanoseconds([&] { sink = sink + 1; })[0];
    const auto print = [&](const char* what, std::array<double, 1> ns) { std::printf("part\tbody\t%s\t%.1f\n", what, std::max(0.0, ns[0] - loop)); };
    print("an object by its id", nanoseconds([&] { sink = sink + (context->GetObject(id) != nullptr); }));
    print("whether an object is of a class", nanoseconds([&] { sink = sink + CKIsChildClassOf(a, CKCID_3DENTITY); }));
    print("a member of a group", nanoseconds([&] { sink = sink + (group->GetObject(0) != nullptr); }));
    print("an entity's position", nanoseconds([&] { a->GetPosition(&to); sink = sink + 1; }));
    print("an entity's position, in another's space", nanoseconds([&] { a->GetPosition(&to, b); sink = sink + 1; }));
    print("a point through a matrix", nanoseconds([&] { a->Transform(&to, &at); sink = sink + 1; }));
    for (CK3dEntity* moved : {a, b})
        while (moved->GetChildrenCount() > 0)
            moved->RemoveChild(moved->GetChild(0));
    a->SetParent(nullptr);
    b->SetParent(nullptr);
    print("moving an entity", nanoseconds([&] { a->SetPosition(&at); sink = sink + 1; }));
    b->SetParent(a);
    print("moving a child, in its parent's space", nanoseconds([&] { b->SetPosition(&at, a); sink = sink + 1; }));
    print("moving an entity with a child", nanoseconds([&] { a->SetPosition(&at); sink = sink + 1; }));
    const X87Follow follow{1000.0f / 66.0f, {5.0f, 0.8f, 5.0f}, {0.3f, 0.5f, 0.3f}, {0.0f, 0.0f, 0.0f}, {1.0f, 2.0f, 3.0f}, {0.4f, 0.1f, 0.7f}, {0.02f, 0.01f, 0.03f}};
    print("TT Set Dynamic Position's arithmetic", nanoseconds([&] { sink = sink + (X87FollowStep(follow).x > 0.0f); }));
    print("TT Extra's, for one ball that circles", nanoseconds([&] { sink = sink + (X87OrbitStep(at, a->GetWorldMatrix()).x > 0.0f); }));
    print("an entity's box", nanoseconds([&] { sink = sink + (a->GetBoundingBox(TRUE).Max.x > 0.0f); }));
    print("a manager by its guid", nanoseconds([&] { sink = sink + (context->GetManagerByGuid(COLLISION_MANAGER_GUID) != nullptr); }));
    auto* const collisions = static_cast<CKCollisionManager*>(context->GetManagerByGuid(COLLISION_MANAGER_GUID));
    print("two boxes", nanoseconds([&] { sink = sink + collisions->BoxBoxIntersection(a, FALSE, TRUE, b, FALSE, TRUE); }));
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
void wait_long(World& world) {
    int frames = 1000;
    world.block()->SetLocalParameterValue(1, &frames);
}

// An object for the block's input, for good.
void give(World& world, int input, CKObject* object) {
    CKParameterLocal* value = world.source(world.block()->GetInputParameter(input)->GetGUID());
    const CK_ID id = object ? object->GetID() : 0;
    value->SetValue(&id, sizeof id);
    world.block()->GetInputParameter(input)->SetDirectSource(value);
}
CK3dEntity* entity(World& world, float x) {
    char name[] = "Placed";
    auto* e = static_cast<CK3dEntity*>(world.context()->CreateObject(CKCID_3DOBJECT, name));
    Random random(7);
    e->SetCurrentMesh(static_cast<CKMesh*>(world.pick(CKCID_MESH, random)));
    const VxVector at(x, 0.0f, 0.0f);
    e->SetPosition(&at);
    return e;
}
// The game's: a target of its own, no coordinate system, no limit. The timed
// calls find it where the ones before took it, beside the object it follows.
void follow(World& world) {
    CKBehavior* block = world.block();
    block->UseTarget(TRUE);
    CKParameterLocal* target = world.source(block->GetTargetParameter()->GetGUID());
    const CK_ID id = entity(world, 1.0f)->GetID();
    target->SetValue(&id, sizeof id);
    block->GetTargetParameter()->SetDirectSource(target);
    give(world, 0, entity(world, 5.0f));
    give(world, 10, nullptr);
    CKBOOL on = TRUE;
    block->SetLocalParameterValue(0, &on);
}
template <int Members>
void near_one(World& world) {
    char name[] = "Placed";
    auto* group = static_cast<CKGroup*>(world.context()->CreateObject(CKCID_GROUP, name));
    for (int i = 0; i < Members; ++i)
        group->AddObject(entity(world, static_cast<float>(10 * (i + 1))));
    give(world, 0, group);
    give(world, 2, entity(world, 0.0f));
}
void apart(World& world) {
    give(world, 0, entity(world, 0.0f));
    give(world, 1, entity(world, 50.0f));
}
// Switched on, the ball too far away to set it off: the small balls circle.
void circling(World& world) {
    give(world, 0, entity(world, 5000.0f));
    world.block()->ActivateInput(0);
    world.block()->Execute(1000.0f / 66.0f);
    scan_outputs(world.script(), world.block());
}

const struct {
    const char* file;
    const char* what;
    void (*prepare)(World&, Random&);
    void (*state)(World&) = nullptr;
} kUsual[] = {
    {"Logics/Behaviors/DoOp.cpp", "float + float", add_floats},
    {"Logics/Behaviors/Test.cpp", "two floats", compare_floats},
    {"TT_Toolbox_RT/Behaviors/ScaleableProximity.cpp", "counting down", nullptr, wait_long},
    {"TT_Toolbox_RT/Behaviors/ScaleableProximity.cpp", "measuring", nullptr},
    {"TT_Toolbox_RT/Behaviors/SetDynamicPosition.cpp", "following", nullptr, follow},
    {"Logics/Behaviors/GetNearestInGroup.cpp", "of one", nullptr, near_one<1>},
    {"Logics/Behaviors/GetNearestInGroup.cpp", "of five", nullptr, near_one<5>},
    {"Collision/Behaviors/BoxBoxIntersection.cpp", "apart", nullptr, apart},
    {"TT_Gravity_RT/Behaviors/Extra.cpp", "circling", make_extra, circling},
};

void measure(World& world, const std::vector<Kernel>& kernels, const Kernel& k, const char* what, void (*prepare)(World&, Random&),
             void (*state)(World&)) {
    Random random(7);
    if (!world.build(k.guid, prepare, true, random))
        return;
    for (int i = 0; i < world.block()->GetOutputParameterCount(); ++i)
        connect(world, i, 1);
    if (state)
        state(world);
    Bench bench(world, kernels, k);
    for (const bool input : {true, false}) {
        const auto ns = bench.cost(input);
        std::printf("block\t%s%s%s\t%s\t%d\t%d\t%.1f\t%.1f\t%.1f", world.block()->GetPrototypeName(), *what ? ", " : "", what,
                    input ? "on" : "off", bench.opened(input), world.block()->GetOutputCount(), ns[0], ns[1], ns[2]);
        if (bench.by_instruction())
            std::printf("\t%.1f\t%.1f", ns[3], ns[4]);
        std::printf("\n");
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
        body_parts(world);
    }
    // Every output parameter with one destination, every input fed by a
    // parameter of the script. "input": whether the first input port is active.
    std::printf("block\tname\tinput\topened\tof\tCK\tnothing\tkernel\tcall\tcall and owed\n");
    const Kernel* last = nullptr;
    for (const Kernel& k : kernels) {
        if ((which.empty() ? !reck2::blocks::row_of(k) : !std::strstr(k.source, which.c_str())) ||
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
