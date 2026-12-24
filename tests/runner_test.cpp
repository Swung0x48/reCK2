// Scripts of the classes on compiled code (blocks/runner.hpp): what a runner owes CK around every run, and the writes
// into the scheduler's state it is not told of or that come from the wrong side. That whole games run as they should is
// the player's gate.

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "CKAll.h"
#include "reck2/blocks/runner.hpp"
#include "reck2/ck/context.hpp"
#include "test.hpp"

void reck2_all_kernels(std::vector<reck2::blocks::Kernel>& out);

namespace {

const CKGUID BinarySwitch(0xeb506901, 0x984afccc);

struct Scene;
std::map<CKContext*, Scene*> scenes;  // for the function of the blocks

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

    explicit Scene(bool kernels = true) {
        CKContext* c = nullptr;
        CKCreateContext(&c, nullptr, 0, 0);
        context.reset(c);
        scenes[c] = this;
        std::vector<reck2::blocks::Kernel> all;
        reck2_all_kernels(all);
        runner = reck2::blocks::make_runner(*c, all, kernels);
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
        b->SetFunction([](const CKBehaviorContext& c) -> int {
            Scene& s = *scenes.at(c.Context);
            s.log += c.Behavior->GetName();
            c.Behavior->ActivateInput(0, FALSE);
            c.Behavior->ActivateOutput(0);
            return s.during ? s.during(c.Behavior) : CKBR_OK;
        });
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

}  // namespace

int main() {
    reck2::test::Suite suite;

    suite.run("Around a block: it is current and the context's, both counted; nobody is current afterwards",
              [](reck2::test::Suite& t) {
                  Scene s;
                  CKBehavior* const a = s.block("a");
                  s.link(s.script->GetInput(0), a->GetInput(0), 0);
                  s.during = [&](CKBehavior* b) {
                      RECK2_CHECK(t, s.context->GetBehaviorManager()->m_CurrentBehavior == b);
                      return CKBR_ACTIVATENEXTFRAME;
                  };
                  const CKStats before = s.context->m_Stats;
                  s.start();
                  RECK2_CHECK(t, s.frame() == "a" && a->IsActive() && s.script->IsActive());
                  RECK2_CHECK(t, s.context->m_Stats.BuildingBlockExecuted == before.BuildingBlockExecuted + 1);
                  RECK2_CHECK(t, s.context->m_Stats.BehaviorsExecuted == before.BehaviorsExecuted + 2);
                  RECK2_CHECK(t, !s.context->GetBehaviorManager()->m_CurrentBehavior);
                  s.during = nullptr;
                  RECK2_CHECK(t, s.frame() == "a" && !a->IsActive() && !s.script->IsActive());
              });

    // By its port; by CKBehavior::ActivateOutput it is missed (own/runner.hpp).
    suite.run("An output somebody else opens is fired at the next scan, of a block with a kernel too",
              [](reck2::test::Suite& t) {
                  for (const bool in_a_call : {false, true}) {
                      Scene s;
                      CKBehavior* const stays = s.block("s");
                      CKBehavior* const next = s.block("n");
                      CKBehavior* const plain = s.block("p");
                      CKBehavior* const own = s.make("Switch");
                      own->InitFromGuid(BinarySwitch);
                      s.script->AddSubBehavior(own);
                      s.link(s.script->GetInput(0), stays->GetInput(0), 0);
                      s.link(plain->GetOutput(0), next->GetInput(0), 0);
                      s.link(own->GetOutput(0), next->GetInput(0), 0);
                      CKBehaviorIO* opens = nullptr;  // in the next call of `stays`
                      s.during = [&](CKBehavior* b) {
                          if (b == stays && opens)
                              std::exchange(opens, nullptr)->Activate(TRUE);
                          return b == stays ? CKBR_ACTIVATENEXTFRAME : CKBR_OK;
                      };
                      s.start();
                      RECK2_CHECK(t, s.frame() == "s" && s.frame() == "s");
                      for (CKBehavior* const b : {plain, own}) {
                          if (in_a_call) {
                              opens = b->GetOutput(0);
                              RECK2_CHECK(t, s.frame() == "s");
                          } else {
                              b->GetOutput(0)->Activate(TRUE);
                          }
                          RECK2_CHECK(t, s.frame() == "ns" && !b->IsOutputActive(0));
                          RECK2_CHECK(t, s.frame() == "s");
                      }
                  }
              });

    suite.run("A countdown somebody writes counts, of a link with a delay of 1 too", [](reck2::test::Suite& t) {
        for (const int delay : {1, 3}) {
            Scene s;
            CKBehavior* const a = s.block("a");
            CKBehavior* const b = s.block("b");
            s.link(s.script->GetInput(0), a->GetInput(0), 0);
            CKBehaviorLink* const l = s.link(a->GetOutput(0), b->GetInput(0), delay);
            const auto until_b = [&] {
                int frames = 0;
                while (frames < 20 && s.frame() != "b")
                    ++frames;
                return frames;
            };
            const auto run = [&](int first, int second) {
                s.start();
                l->SetActivationDelay(first);
                s.frame();
                if (second)
                    l->SetActivationDelay(second);
                return until_b();
            };
            l->SetActivationDelay(0);
            RECK2_CHECK(t, run(0, 0) == delay - 1);
            RECK2_CHECK(t, run(5, 0) == 4 && l->GetActivationDelay() == 0);
            if (delay > 1)
                RECK2_CHECK(t, run(0, 6) == 6);
            RECK2_CHECK(t, run(0, 0) == delay - 1 && !s.script->IsActive());
        }
    });

    suite.run("A script made or edited while the runner is there runs as it is", [](reck2::test::Suite& t) {
        Scene s(false);
        CKBehavior* const a = s.block("a");
        s.link(s.script->GetInput(0), a->GetInput(0), 0);
        s.start();
        RECK2_CHECK(t, s.frame() == "a");
        CKBehavior* const b = s.block("b");
        s.link(a->GetOutput(0), b->GetInput(0), 0);
        s.start();
        RECK2_CHECK(t, s.frame() == "ab");
        s.context->DestroyObject(a);
        s.start();
        RECK2_CHECK(t, s.frame().empty() && !s.script->IsActive());
    });

    suite.run("a block executed again while its kernel runs opens its output in the port, for who executed it",
              [](reck2::test::Suite& t) {
                  static CKBehavior* target;
                  static int seen;
                  const CKGUID Again(0x11112222, 0x33334444);
                  for (const bool kernels : {false, true}) {
                      Scene s(kernels);
                      CKBehavior* const own = s.make("Switch");
                      own->InitFromGuid(BinarySwitch);
                      s.script->AddSubBehavior(own);
                      s.link(s.script->GetInput(0), own->GetInput(0), 0);
                      // its condition is computed by an operation that executes the block once more
                      CKParameterManager* const pm = s.context->GetParameterManager();
                      pm->RegisterOperationType(Again, const_cast<char*>("Again"));
                      pm->RegisterOperationFunction(Again, CKPGUID_BOOL, CKPGUID_NONE, CKPGUID_NONE,
                          [](CKContext*, CKParameterOut* res, CKParameterIn*, CKParameterIn*) {
                              if (seen < 0) {
                                  seen = 0;
                                  target->Execute(0.0f);
                                  seen = target->IsOutputActive(0) ? 1 : 0;
                              }
                              const CKBOOL yes = TRUE;
                              if (res)
                                  res->SetValue(&yes);
                          });
                      auto* const op = static_cast<CKParameterOperation*>(s.context->CreateObject(CKCID_PARAMETEROPERATION));
                      op->Reconstruct(nullptr, Again, CKPGUID_BOOL, CKPGUID_NONE, CKPGUID_NONE);
                      s.script->AddParameterOperation(op);
                      RECK2_CHECK(t, own->GetInputParameter(0)->SetDirectSource(op->GetOutParameter()) == CK_OK);
                      target = own;
                      seen = -1;
                      s.start();
                      s.frame();
                      RECK2_CHECK(t, seen == 1);
                  }
              });

    return suite.finish();
}
