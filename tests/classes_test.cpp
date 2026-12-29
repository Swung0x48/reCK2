// The script classes (src/classes) through CK's API alone. Edits: each is an edit of the program module and marks its
// root, and what a member answers afterwards is what CK's would. The frame loop: the rules the recorded frames cannot
// show; what they can is the trace replay's.

#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "../src/classes/access.hpp"
#include "CKAll.h"
#include "reck2/ck/context.hpp"
#include "reck2/own/frame_record.hpp"
#include "test.hpp"

namespace {

struct Close {
    void operator()(CKContext* c) const { CKCloseContext(c); }
};
using ContextPtr = std::unique_ptr<CKContext, Close>;

ContextPtr open() {
    CKContext* c = nullptr;
    CKCreateContext(&c, nullptr, 0, 0);
    return ContextPtr(c);
}

CKBehavior* graph(CKContext* c, const char* name) {
    auto* b = static_cast<CKBehavior*>(c->CreateObject(CKCID_BEHAVIOR, const_cast<char*>(name)));
    b->UseGraph();
    return b;
}

// How many roots were edited since the last call.
std::size_t edited(CKContext* c) {
    return reck2::ck::context_of(*c).vm().module.take_edited().size();
}

int nothing(const CKBehaviorContext&) {
    return CKBR_OK;
}

// A context whose scripts are written down when they run, and whose world objects are numbers.
struct Frames : reck2::own::ScriptRunner {
    Frames() { engine().runner = this; }

    CKContext& ck() const { return *context; }
    CKBehaviorManager& manager() const { return *context->GetBehaviorManager(); }
    reck2::own::Engine& engine() const { return reck2::own::Access::engine(context.get()); }
    CKBeObject* object(CK_ID id) const { return reck2::ck::context_of(*context).world_object(id); }

    CKBehavior* script(const char* name) const {
        CKBehavior* const s = graph(context.get(), name);
        s->SetType(CKBEHAVIORTYPE_SCRIPT);
        s->Activate(TRUE, FALSE);
        return s;
    }
    void give(CK_ID owner, const std::vector<CKBehavior*>& scripts) const {
        std::vector<CK_ID> ids;
        for (CKBehavior* const s : scripts)
            ids.push_back(s->GetID());
        reck2::ck::context_of(*context).set_scripts(owner, ids);
    }

    void prepare() override { log.emplace_back("|"); }
    int run(reck2::program::BehaviorId b, float) override {
        CKBehavior* const s = reck2::ck::context_of(*context).behavior(b);
        log.emplace_back(s->GetName());
        if (manager().m_CurrentBehavior != s)
            log.emplace_back("somebody else is current");
        if (during)
            during(s);
        return CKBR_OK;
    }
    void touched(reck2::program::BehaviorId b) override {
        if (on_touch)
            on_touch(reck2::ck::context_of(*context).behavior(b));
    }

    // The scripts of one more frame, the preparing among them as "|".
    std::vector<std::string> frame() {
        log.clear();
        manager().Execute(20.0f);
        return log;
    }

    ContextPtr context = open();
    std::vector<std::string> log;
    std::function<void(CKBehavior*)> during, on_touch;
};
using Log = std::vector<std::string>;

}  // namespace

int main() {
    reck2::test::Suite suite;

    suite.run("A graph with two children and a link: owners, order and what goes with a child",
              [](reck2::test::Suite& t) {
                  const ContextPtr c = open();
                  CKBehavior* script = graph(c.get(), "Script");
                  CKBehavior* a = graph(c.get(), "A");
                  CKBehavior* b = graph(c.get(), "B");
                  RECK2_CHECK(t, script->AddSubBehavior(a) == CK_OK && script->AddSubBehavior(b) == CK_OK);
                  RECK2_CHECK(t, a->GetParent() == script && !b->GetOwnerScript());  // not said to be a script
                  RECK2_CHECK(t, script->AddSubBehavior(a) == CK_OK && script->GetSubBehaviorCount() == 2);

                  CKBehaviorIO* out = a->CreateOutput("Out");
                  CKBehaviorIO* in = b->CreateInput("In");
                  auto* link = static_cast<CKBehaviorLink*>(c->CreateObject(CKCID_BEHAVIORLINK));
                  link->SetInBehaviorIO(out);
                  link->SetOutBehaviorIO(in);
                  link->SetInitialActivationDelay(3);
                  link->ResetActivationDelay();
                  RECK2_CHECK(t, script->AddSubBehaviorLink(link) == CK_OK);
                  RECK2_CHECK(t, link->GetActivationDelay() == 3 && link->GetInBehaviorIO() == out);
                  RECK2_CHECK(t, a->GetOutputPosition(out) == 0 && out->GetOwner() == a &&
                                     out->GetType() == CK_BEHAVIORIO_OUT);
                  RECK2_CHECK(t, script->GetSubBehaviorLink(0) == link);

                  // An order is a permutation of the children, or nothing changes.
                  CKBehavior* const swapped[] = {b, a};
                  CKBehavior* const twice[] = {b, b};
                  edited(c.get());
                  RECK2_CHECK(t, !script->SetSubBehaviorOrder(twice, 2) && !script->SetSubBehaviorOrder(swapped, 1));
                  RECK2_CHECK(t, script->GetSubBehavior(0) == a && edited(c.get()) == 0);
                  RECK2_CHECK(t, script->SetSubBehaviorOrder(swapped, 2) && script->GetSubBehavior(0) == b);
                  RECK2_CHECK(t, edited(c.get()) == 1);

                  // A port says nothing to the module when it is only activated.
                  a->ActivateOutput(0);
                  RECK2_CHECK(t, a->IsOutputActive(0) && out->IsActive() && edited(c.get()) == 0);

                  RECK2_CHECK(t, script->RemoveSubBehavior(a) == a && !a->GetParent() &&
                                     script->GetSubBehaviorCount() == 1);
              });

    suite.run("An output copies to its destinations, SetValueOnly does not; an input reads through a shared source",
              [](reck2::test::Suite& t) {
                  const ContextPtr c = open();
                  CKBehavior* script = graph(c.get(), "Script");
                  CKParameterOut* out = script->CreateOutputParameter("Out", CKPGUID_INT);
                  CKParameterLocal* local = script->CreateLocalParameter("Local", CKPGUID_INT);
                  RECK2_CHECK(t, out->AddDestination(local) == CK_OK && out->GetDestinationCount() == 1);
                  int v = 5, r = 0;
                  edited(c.get());
                  RECK2_CHECK(t, out->SetValue(&v) == CK_OK && local->GetValue(&r) == CK_OK && r == 5);
                  v = 6;
                  RECK2_CHECK(t, out->SetValueOnly(&v) == CK_OK && local->GetValue(&r) == CK_OK && r == 5);
                  RECK2_CHECK(t, out->GetValue(&r) == CK_OK && r == 6);
                  RECK2_CHECK(t, edited(c.get()) == 0);  // a value is no part of the program

                  CKBehavior* child = graph(c.get(), "Child");
                  script->AddSubBehavior(child);
                  CKParameterIn* outer = script->CreateInputParameter("Outer", CKPGUID_INT);
                  CKParameterIn* inner = child->CreateInputParameter("Inner", CKPGUID_INT);
                  edited(c.get());
                  RECK2_CHECK(t, inner->ShareSourceWith(outer) == CK_OK && inner->GetSharedSource() == outer);
                  RECK2_CHECK(t, outer->SetDirectSource(local) == CK_OK && inner->GetRealSource() == local);
                  RECK2_CHECK(t, child->GetInputParameterValue(0, &r) == CK_OK && r == 5);
                  RECK2_CHECK(t, edited(c.get()) == 1);
              });

    suite.run("A block's own function, an input's type, a removed port; the state of a port outlives its block",
              [](reck2::test::Suite& t) {
                  const ContextPtr c = open();
                  CKBehavior* script = graph(c.get(), "Script");
                  auto* block = static_cast<CKBehavior*>(c->CreateObject(CKCID_BEHAVIOR, "Block"));
                  script->AddSubBehavior(block);
                  block->UseFunction();
                  block->SetFunction(nothing);
                  RECK2_CHECK(t, block->IsUsingFunction() && block->GetFunction() == nothing);

                  CKBehaviorIO* first = block->CreateInput("0");
                  CKBehaviorIO* second = block->CreateInput("1");
                  RECK2_CHECK(t, block->RemoveInput(0) == first && block->GetInput(0) == second);
                  RECK2_CHECK(t, block->GetInputCount() == 1 && first->GetOwner() == block);

                  CKParameterIn* p = block->CreateInputParameter("P", CKPGUID_FLOAT);
                  p->SetGUID(CKPGUID_INT);
                  RECK2_CHECK(t, p->GetGUID() == CKPGUID_INT);
                  p->SetName("Q");
                  RECK2_CHECK(t, std::strcmp(p->GetName(), "Q") == 0);

                  // What goes with a block is told by the dependency services; what does not keeps its state.
                  second->Activate();
                  RECK2_CHECK(t, c->DestroyObject(block) == CK_OK && script->GetSubBehaviorCount() == 0);
                  RECK2_CHECK(t, second->IsActive() && !second->GetOwner());
                  RECK2_CHECK(t, reck2::ck::context_of(*c).check_fields().differing == 0);
              });

    suite.run("What a dynamic behavior makes, a refused prototype, and Activate on what was never reset",
              [](reck2::test::Suite& t) {
                  const ContextPtr c = open();
                  auto* made = static_cast<CKBehavior*>(
                      c->CreateObject(CKCID_BEHAVIOR, const_cast<char*>("Made"), CK_OBJECTCREATION_DYNAMIC));
                  made->SetAsTargetable();
                  RECK2_CHECK(t, made->UseTarget() == CK_OK && !made->GetTargetParameter()->IsDynamic());
                  RECK2_CHECK(t, made->IsDynamic() && made->CreateInput(nullptr)->IsDynamic());
                  RECK2_CHECK(t, !made->CreateInputParameter(nullptr, CKPGUID_INT)->IsDynamic() &&
                                     !made->CreateOutputParameter(nullptr, CKPGUID_INT)->IsDynamic() &&
                                     !made->CreateLocalParameter(nullptr, CKPGUID_INT)->IsDynamic());
                  const CKParameterType type = c->GetParameterManager()->ParameterGuidToType(CKPGUID_INT);
                  RECK2_CHECK(t, !made->InsertInputParameter(0, nullptr, type)->IsDynamic() &&
                                     !made->InsertOutputParameter(0, nullptr, type)->IsDynamic());

                  CKBehavior* script = graph(c.get(), "Script");
                  CKBehavior* child = graph(c.get(), "Child");
                  script->AddSubBehavior(child);
                  const CKGUID known = reck2::ck::Context::prototypes().front().prototype->GetGuid();
                  RECK2_CHECK(t, child->InitFromGuid(known) == CKERR_INVALIDOBJECT);
                  RECK2_CHECK(t, child->GetType() == CKBEHAVIORTYPE_BEHAVIOR && child->GetFlags() == CKBEHAVIOR_NONE);

                  // Reset ends it once: from then on the flag word is not 0.
                  child->CreateInput(nullptr);
                  child->ActivateInput(0);
                  child->Activate(FALSE, FALSE);
                  RECK2_CHECK(t, !child->IsInputActive(0) && child->GetFlags() == CKBEHAVIOR_LAUNCHEDONCE);
                  child->ActivateInput(0);
                  child->Activate(FALSE, FALSE);
                  RECK2_CHECK(t, child->IsInputActive(0));
              });

    suite.run("Update says it edited something only when it did", [](reck2::test::Suite& t) {
        const ContextPtr c = open();
        CKBehavior* script = graph(c.get(), "Script");
        const CKGUID some(0x33cc6b49, 0x3589282b);
        auto* sum = static_cast<CKParameterOperation*>(c->CreateObject(CKCID_PARAMETEROPERATION));
        sum->Reconstruct(nullptr, some, CKPGUID_INT, CKPGUID_INT, CKPGUID_INT);
        RECK2_CHECK(t, script->AddParameterOperation(sum) == CK_OK && edited(c.get()) == 1);
        sum->Update();
        RECK2_CHECK(t, edited(c.get()) == 0);
        sum->GetInParameter1()->SetOwner(script);
        sum->Update();
        RECK2_CHECK(t, edited(c.get()) == 1 && sum->GetInParameter1()->GetOwner() == sum);
    });

    suite.run("A parameter of an operation keeps the name its author gave it", [](reck2::test::Suite& t) {
        const ContextPtr c = open();
        const CKGUID some(0x33cc6b49, 0x3589282b);
        auto* sum = static_cast<CKParameterOperation*>(c->CreateObject(CKCID_PARAMETEROPERATION));
        sum->Reconstruct(nullptr, some, CKPGUID_INT, CKPGUID_INT, CKPGUID_INT);
        RECK2_CHECK(t, std::strcmp(sum->GetInParameter1()->GetName(), "Pin 0") == 0);
        sum->GetInParameter1()->SetName("Speed");
        sum->Update();
        RECK2_CHECK(t, std::strcmp(sum->GetInParameter1()->GetName(), "Speed") == 0);
    });

    suite.run("The order of children and of a port's links, a pending link, and what a deletion takes from the others",
              [](reck2::test::Suite& t) {
                  const ContextPtr c = open();
                  CKBehavior* script = graph(c.get(), "Script");
                  CKBehavior* child[4];
                  for (CKBehavior*& b : child) {
                      b = graph(c.get(), "Child");
                      script->AddSubBehavior(b);
                  }
                  child[3]->SetPriority(-1);
                  for (int i = 0; i < 4; ++i)  // a sort puts equal ones in an order of its own
                      child[i] = script->GetSubBehavior(i);
                  CKBehaviorIO* const out = child[0]->CreateOutput("Out");
                  CKBehaviorLink* link[3];
                  for (CKBehaviorLink*& l : link) {
                      l = static_cast<CKBehaviorLink*>(c->CreateObject(CKCID_BEHAVIORLINK));
                      l->SetInBehaviorIO(out);
                      l->SetOutBehaviorIO(child[1]->CreateInput("In"));
                      script->AddSubBehaviorLink(l);
                  }
                  edited(c.get());
                  RECK2_CHECK(t, script->MoveSubBehavior(0, 3) != CK_OK && script->MoveSubBehavior(-1, 0) != CK_OK);
                  RECK2_CHECK(t, out->MoveLink(0, 3) != CK_OK && !out->GetLink(3) && edited(c.get()) == 0);
                  RECK2_CHECK(t, script->MoveSubBehavior(0, 2) == CK_OK && script->GetSubBehavior(0) == child[1] &&
                                     script->GetSubBehavior(1) == child[2] && script->GetSubBehavior(2) == child[0]);
                  RECK2_CHECK(t, edited(c.get()) == 1);
                  CKBehavior* const between[] = {child[1], child[3], child[2], child[0]};
                  script->SetSubBehaviorOrder(between, 4);
                  RECK2_CHECK(t, script->MoveSubBehavior(0, 2) != CK_OK && script->MoveSubBehavior(3, 0) != CK_OK);
                  RECK2_CHECK(t, script->MoveSubBehavior(3, 2) == CK_OK && script->GetSubBehavior(2) == child[0]);
                  edited(c.get());
                  RECK2_CHECK(t, out->MoveLink(2, 0) == CK_OK && out->GetLinkCount() == 3 && edited(c.get()) == 1);
                  RECK2_CHECK(t, out->GetLink(0) == link[2] && out->GetLink(1) == link[0] && out->GetLink(2) == link[1]);

                  RECK2_CHECK(t, !link[0]->IsActivationPending());
                  reck2::own::Access::countdown(*link[0]).waiting = 1;
                  RECK2_CHECK(t, link[0]->IsActivationPending());
                  script->RemoveSubBehaviorLink(link[0]);
                  RECK2_CHECK(t, !link[0]->IsActivationPending());

                  // The link is in no graph now, the port in no list: the deletion itself tells them.
                  child[0]->RemoveOutput(0);
                  child[0]->ModifyObjectFlags(CK_OBJECT_TOBEDELETED, 0);
                  out->CheckPreDeletion();
                  RECK2_CHECK(t, !out->GetOwner());
                  out->ModifyObjectFlags(CK_OBJECT_TOBEDELETED, 0);
                  link[0]->CheckPreDeletion();
                  RECK2_CHECK(t, !link[0]->GetInBehaviorIO() && link[0]->GetOutBehaviorIO());

                  child[1]->SetParent(child[2]);
                  RECK2_CHECK(t, child[1]->GetParent() == child[2] && child[2]->GetSubBehaviorCount() == 0);
              });

    suite.run("A frame: requests come with the next one, a skipped script keeps its object, one without scripts leaves",
              [](reck2::test::Suite& t) {
                  Frames f;
                  CKBehavior* a = f.script("a");
                  CKBehavior* b = f.script("b");
                  f.give(900, {a});
                  f.give(901, {b});
                  f.object(901)->SetPriority(1);
                  f.manager().AddObjectNextFrame(f.object(900));
                  f.manager().AddObjectNextFrame(f.object(901));
                  RECK2_CHECK(t, f.manager().m_BeObjects.Size() == 0 && f.frame() == Log({"|", "b", "a"}));
                  RECK2_CHECK(t, f.manager().m_CurrentBehavior == nullptr && f.manager().m_Behaviors.Size() == 0);

                  // The flags of a request wait for the pass; Activate is there at once.
                  f.during = [&](CKBehavior* s) {
                      if (s == b)
                          a->Activate(FALSE, FALSE);
                  };
                  b->ModifyFlags(reck2::program::behavior_flags::Skipped, 0);
                  a->ModifyFlags(CKBEHAVIOR_DEACTIVATENEXTFRAME, 0);
                  RECK2_CHECK(t, a->IsActive() && f.frame() == Log({"|"}) && !a->IsActive());
                  RECK2_CHECK(t, f.manager().GetObjectsCount() == 2);  // a's object leaves with the next frame
                  a->ModifyFlags(CKBEHAVIOR_ACTIVATENEXTFRAME, 0);
                  b->ModifyFlags(0, reck2::program::behavior_flags::Skipped);
                  RECK2_CHECK(t, f.frame() == Log({"|", "b"}) && f.manager().GetObjectsCount() == 1);
                  RECK2_CHECK(t, (a->GetFlags() & CKBEHAVIOR_ACTIVATENEXTFRAME) != 0);  // nobody looked at it

                  // This deliberately detaches the stand-in VM. Only a full CK
                  // engine has the built-in interpreter (tools/ck-runtime).
                  f.engine().runner = nullptr;
                  f.log.clear();
                  RECK2_CHECK(t, f.manager().Execute(20.0f) == CKERR_NOTINITIALIZED);
                  RECK2_CHECK(t, b->Execute(20.0f) == CKBR_GENERICERROR && f.log.empty());
              });

    suite.run("As many requests to come as to go: an object that was not there comes", [](reck2::test::Suite& t) {
        Frames f;
        f.give(900, {f.script("a")});
        f.manager().AddObjectNextFrame(f.object(900));
        f.manager().RemoveObjectNextFrame(f.object(900));
        RECK2_CHECK(t, f.frame() == Log({"|", "a"}) && f.manager().GetObjectsCount() == 1);
    });

    suite.run("The stand-in world runs scripts: a function that does not ask for more ends, and its object leaves",
              [](reck2::test::Suite& t) {
                  const ContextPtr c = open();
                  CKBehavior* script = graph(c.get(), "Script");
                  script->SetType(CKBEHAVIORTYPE_SCRIPT);
                  script->UseFunction();
                  script->SetFunction(nothing);
                  script->Activate(TRUE, FALSE);
                  reck2::ck::Context& world = reck2::ck::context_of(*c);
                  world.set_scripts(900, {script->GetID()});
                  CKBehaviorManager& manager = *c->GetBehaviorManager();
                  manager.AddObject(world.world_object(900));
                  world.vm().store.sync(world.vm().module);  // the VM learns of the script and its function
                  world.sync();
                  manager.Execute(20.0f);
                  RECK2_CHECK(t, !script->IsActive() && manager.GetObjectsCount() == 1);
                  manager.Execute(20.0f);  // it had an active script in the last one
                  manager.Execute(20.0f);
                  RECK2_CHECK(t, manager.GetObjectsCount() == 0);
              });

    suite.run("A script that comes in the activation pass counts, one that comes while the scripts run waits",
              [](reck2::test::Suite& t) {
                  Frames f;
                  CKBehavior* a = f.script("a");
                  CKBehavior* b = f.script("b");
                  CKBehavior* c = f.script("c");
                  a->ModifyFlags(CKBEHAVIOR_ACTIVATENEXTFRAME | CKBEHAVIOR_RESETNEXTFRAME, 0);
                  c->ModifyFlags(CKBEHAVIOR_DEACTIVATENEXTFRAME, 0);
                  f.give(900, {a});
                  f.manager().AddObject(f.object(900));
                  f.on_touch = [&](CKBehavior* s) {
                      if (s == a)
                          f.give(900, {a, c});
                  };
                  f.during = [&](CKBehavior*) { f.give(900, {a, c, b}); };
                  RECK2_CHECK(t, f.frame() == Log({"|", "a"}) && !c->IsActive());
                  RECK2_CHECK(t, f.frame() == Log({"|", "a", "b"}));
              });

    suite.run("What a file brings has its values together", [](reck2::test::Suite& t) {
        const ContextPtr c = open();
        CKBehaviorManager& m = *c->GetBehaviorManager();
        const auto arena = [&] {
            auto* const p = static_cast<CKParameterLocal*>(c->CreateObject(CKCID_PARAMETERLOCAL));
            p->SetGUID(CKPGUID_INT);
            return reck2::own::Access::engine(c.get()).scripts.nodes.value(reck2::own::Access::id(p))->arena;
        };
        const auto before = arena();
        RECK2_CHECK(t, m.GetValidFunctionsMask() & CKMANAGER_FUNC_PreLoad);
        RECK2_CHECK(t, m.GetValidFunctionsMask() & CKMANAGER_FUNC_PostLoad);
        m.PreLoad();
        const auto first = arena();
        RECK2_CHECK(t, first != before && arena() == first);
        m.PostLoad();
        RECK2_CHECK(t, arena() == before);
        m.PreLoad();
        RECK2_CHECK(t, arena() != first);
        m.PostLoad();
    });

    suite.run("Nobody asks for a time when nobody wants it", [](reck2::test::Suite& t) {
        // Here a clock answers 1 ms whenever it is read (src/ck/vx_time.cpp).
        Frames f;
        CKBehavior* a = f.script("a");
        f.give(900, {a});
        f.manager().AddObject(f.object(900));
        f.frame();
        RECK2_CHECK(t, a->GetLastExecutionTime() == 0.0f && f.ck().m_Stats.TotalBehaviorExecution == 0.0f);
        f.ck().m_ProfilingEnabled = TRUE;
        f.frame();
        RECK2_CHECK(t, a->GetLastExecutionTime() == 1.0f && f.ck().m_Stats.TotalBehaviorExecution == 1.0f);
    });

    suite.run("A frame record goes back with the order of its table, whatever the table held since",
              [](reck2::test::Suite& t) {
                  Frames f;
                  const auto order = [&f] {
                      std::vector<CK_ID> ids;
                      BeObjectTable& table = f.manager().m_BeObjectNextFrame;
                      for (BeObjectTableIt it = table.Begin(); it != table.End(); ++it)
                          ids.push_back(it.GetKey());
                      return ids;
                  };
                  // Three that want the same bucket: the order is the order they came in.
                  const std::vector<CK_ID> close{900, 900 + 512, 900 + 1024};
                  for (const CK_ID id : close)
                      f.manager().AddObjectNextFrame(f.object(id));
                  f.manager().AddObject(f.object(901));
                  const std::vector<CK_ID> before = order();
                  const reck2::own::FrameRecord record = reck2::own::frame_record(f.manager());

                  f.manager().m_BeObjectNextFrame.Clear();
                  f.manager().m_BeObjects.Clear();
                  for (auto id = close.rbegin(); id != close.rend(); ++id)
                      f.manager().AddObjectNextFrame(f.object(*id));
                  RECK2_CHECK(t, order() != before);
                  RECK2_CHECK(t, reck2::own::put_back(f.manager(), record) && order() == before);
                  RECK2_CHECK(t, f.manager().GetObjectsCount() == 1 && f.manager().GetObject(0) == f.object(901));
              });

    suite.run("An own input that a script gets between two runs starts it, and nobody is told", [](reck2::test::Suite& t) {
        static int ran;
        const ContextPtr c = open();
        CKBehavior* const script = graph(c.get(), "Script");
        script->SetType(CKBEHAVIORTYPE_SCRIPT);
        CKBehaviorIO* const start = script->CreateInput("In");
        auto* const block = static_cast<CKBehavior*>(c->CreateObject(CKCID_BEHAVIOR, "Block"));
        block->UseFunction();
        block->SetFunction([](const CKBehaviorContext& context) -> int {
            ++ran;
            context.Behavior->ActivateInput(0, FALSE);
            return CKBR_OK;
        });
        auto* const link = static_cast<CKBehaviorLink*>(c->CreateObject(CKCID_BEHAVIORLINK));
        link->SetInBehaviorIO(start);
        link->SetOutBehaviorIO(block->CreateInput("In"));
        link->SetInitialActivationDelay(0);
        link->ResetActivationDelay();
        script->AddSubBehavior(block);
        script->AddSubBehaviorLink(link);
        script->Activate(TRUE, TRUE);
        reck2::vm::Vm& vm = reck2::ck::context_of(*c).vm();
        vm.store.sync(vm.module);
        reck2::ck::context_of(*c).sync();
        vm.store.add_script(vm.module, reck2::own::Access::id(script));

        ran = 0;
        script->Execute(20.0f);
        script->Execute(20.0f);
        RECK2_CHECK(t, ran == 1);
        script->ActivateInput(0);
        script->Execute(20.0f);
        RECK2_CHECK(t, ran == 2 && !start->IsActive());
        start->Activate();
        script->Execute(20.0f);
        RECK2_CHECK(t, ran == 3 && !start->IsActive());
        start->Activate();
        start->Activate(FALSE);
        script->Execute(20.0f);
        RECK2_CHECK(t, ran == 3);
    });

    return suite.finish();
}
