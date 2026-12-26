#pragma once

// A script of the classes on compiled code, for the tests of what runs it and of its snapshots.

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "CKAll.h"
#include "reck2/blocks/runner.hpp"
#include "reck2/ck/context.hpp"

void reck2_all_kernels(std::vector<reck2::blocks::Kernel>& out);

namespace reck2::test {

struct Scene;
inline std::map<CKContext*, Scene*> scenes;  // for the function of the blocks

inline int pass_on(const CKBehaviorContext& c);

struct Empty {};  // for a context that has no objects yet

// A script of blocks that write down that they ran.
struct Scene {
    struct Close {
        void operator()(CKContext* c) const { CKCloseContext(c); }
    };
    std::unique_ptr<CKContext, Close> context;
    std::unique_ptr<reck2::blocks::GraphRunner> runner;
    CKBehavior* script = nullptr;
    std::string log;
    std::function<int(CKBehavior*)> during;  // what a block does beside passing on

    Scene(Empty, bool kernels) {
        CKContext* c = nullptr;
        CKCreateContext(&c, nullptr, 0, 0);
        context.reset(c);
        scenes[c] = this;
        std::vector<reck2::blocks::Kernel> all;
        reck2_all_kernels(all);
        runner = reck2::blocks::make_runner(*c, all, kernels);
    }
    // The first object it makes gets the number `first_object`.
    explicit Scene(bool kernels = true, int first_object = 1) : Scene(Empty{}, kernels) {
        for (int i = 1; i < first_object; ++i)
            context->DestroyObject(make("gone"));
        script = make("Script");
        script->UseGraph();
        script->SetType(CKBEHAVIORTYPE_SCRIPT);
        script->CreateInput(const_cast<char*>("In"));
    }
    ~Scene() {
        runner.reset();
        scenes.erase(context.get());
    }
    CKBehavior* make(const char* name) {
        return static_cast<CKBehavior*>(context->CreateObject(CKCID_BEHAVIOR, const_cast<char*>(name)));
    }
    // A block with an input and an output that passes on what comes.
    CKBehavior* block(const char* name) {
        CKBehavior* const b = make(name);
        b->SetFunction(pass_on);
        b->CreateInput(const_cast<char*>("In"));
        b->CreateOutput(const_cast<char*>("Out"));
        script->AddSubBehavior(b);
        return b;
    }
    CKBehaviorLink* link(CKBehaviorIO* from, CKBehaviorIO* to, int delay) {
        auto* const l = static_cast<CKBehaviorLink*>(context->CreateObject(CKCID_BEHAVIORLINK));
        l->SetInBehaviorIO(from);
        l->SetOutBehaviorIO(to);
        l->SetInitialActivationDelay(delay);
        l->ResetActivationDelay();
        script->AddSubBehaviorLink(l);
        return l;
    }
    // Who ran in the next frame.
    std::string frame() {
        log.clear();
        runner->prepare();
        if (script->IsActive())
            script->Execute(20.0f);
        return log;
    }
    void start() {
        script->Activate(TRUE, FALSE);
        script->ActivateInput(0);
    }
};

inline int pass_on(const CKBehaviorContext& c) {
    Scene& s = *scenes.at(c.Context);
    s.log += c.Behavior->GetName();
    c.Behavior->ActivateInput(0, FALSE);
    c.Behavior->ActivateOutput(0);
    return s.during ? s.during(c.Behavior) : CKBR_OK;
}

// A scene whose script is run by the script phase, so it may sleep.
struct Phase : Scene {
    CKBeObject* const owner = reck2::ck::context_of(*context).world_object(900);
    CKBehaviorManager& manager = *context->GetBehaviorManager();

    explicit Phase(bool kernels = true) : Scene(kernels) {
        script->SetOwner(owner);
        reck2::ck::context_of(*context).set_scripts(900, {script->GetID()});
        manager.AddObject(owner);
    }
    std::string frame() {
        log.clear();
        manager.Execute(20.0f);
        return log;
    }
};

}  // namespace reck2::test
