// The edit members of the script classes (src/classes), through CK's API alone: each is an edit of the program module
// and marks its root, and what a member answers afterwards is what CK's would. What runs is the trace replay's.

#include <cstring>
#include <memory>

#include "CKAll.h"
#include "reck2/ck/context.hpp"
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

    return suite.finish();
}
