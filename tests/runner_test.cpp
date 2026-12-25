// Scripts of the classes on compiled code (blocks/runner.hpp): what a runner owes CK around every run, and the writes
// into the scheduler's state it is not told of or that come from the wrong side. That whole games run as they should is
// the player's gate.

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

#include "../src/classes/access.hpp"
#include "CKAll.h"
#include "reck2/blocks/sites.hpp"
#include "reck2/lean/native_steps.hpp"
#include "reck2/own/engine_snapshot.hpp"
#include "script_scene.hpp"
#include "test.hpp"

using reck2::test::Scene;

namespace {

const CKGUID BinarySwitch(0xeb506901, 0x984afccc);

// What stands in for the printed code of a script in which one block is on for good.
struct ByHand {
    static inline std::uint32_t graph = 0, output = 0;  // where its state and the block's output lie
    static inline std::uint32_t behavior = 0;            // the block's number
    static inline std::uint64_t bit = 0;                 // as a child
    static inline std::uint64_t wakes = 0;               // other children, switched on before it runs
    static inline void* const* ref = nullptr;            // Frame::ref of the last run
    static bool run(const reck2::lean::native::Frame& f) {
        namespace native = reck2::lean::native;
        native::at<native::Header>(f.s, native::HeaderAt).at = behavior;
        ref = f.ref;
        native::at<native::Graph>(f.s, graph).active |= wakes;
        const bool again = f.host->call(behavior);
        native::at<std::uint32_t>(f.s, output) = 0;
        native::at<native::Graph>(f.s, graph).active = again ? bit : 0;
        return again;
    }
    static inline const reck2::lean::native::Module module{{}, run, [] {}};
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

    // By its port; by CKBehavior::ActivateOutput in snapshot_test. Both go by one rule (own/runner.hpp).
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

    suite.run("printed code runs an outermost Execute of a packed script at rest; else bodies do, and it is said why",
              [](reck2::test::Suite& t) {
                  using reck2::lean::Way;
                  Scene s(false);
                  CKBehavior* const a = s.block("a");
                  s.link(s.script->GetInput(0), a->GetInput(0), 0);
                  // A block that never runs, for a value the code would name.
                  CKBehavior* const choice = s.make("Switch");
                  choice->InitFromGuid(BinarySwitch);
                  s.script->AddSubBehavior(choice);
                  CKParameterLocal* const condition = s.script->CreateLocalParameter(const_cast<char*>("c"), CKPGUID_BOOL);
                  choice->GetInputParameter(0)->SetDirectSource(condition);
                  CKBehavior* const outer = s.make("Outer");  // another script, whose block executes the first
                  outer->UseGraph();
                  outer->SetType(CKBEHAVIORTYPE_SCRIPT);

                  const reck2::program::BehaviorId id_of_a = reck2::own::Access::id(a);
                  int asked = 0;
                  std::uint32_t size = 0;  // of the condition, as the code would have it
                  s.runner->use_printed([&](const auto& script, const reck2::blocks::Sites& sites, const std::string& name, bool counted) {
                      RECK2_CHECK(t, !counted);
                      if (name != "Script")
                          return std::shared_ptr<const reck2::lean::native::Module>();
                      ++asked;
                      size = sites.placement.sites.empty() ? 0 : sites.placement.sites.begin()->second.in[0].place.size;
                      ByHand::graph = sites.placement.graph(0);
                      const auto& children = script.compiled->code.bodies[0].children;
                      const auto is_a = [&](const auto& child) { return script.records.behaviors[child.behavior]->id == id_of_a; };
                      const auto child = std::ranges::find_if(children, is_a);
                      ByHand::behavior = child->behavior;
                      ByHand::bit = std::uint64_t{1} << (child - children.begin());
                      ByHand::output = sites.placement.port(script.compiled->source.behaviors[child->behavior].outputs[0]);
                      return std::shared_ptr<const reck2::lean::native::Module>(std::shared_ptr<void>(), &ByHand::module);
                  });
                  s.during = [](CKBehavior*) { return CKBR_ACTIVATENEXTFRAME; };
                  const auto ran = [&](Way way) { return s.runner->ran().at("Script").by[static_cast<std::size_t>(way)]; };

                  s.start();
                  a->Activate(TRUE, FALSE);
                  s.script->ActivateInput(0, FALSE);
                  RECK2_CHECK(t, s.frame() == "a" && s.frame() == "a" && a->IsActive() && s.script->IsActive());
                  RECK2_CHECK(t, asked == 1 && size == sizeof(CKBOOL) && ran(Way::Native) == 2);

                  // Somebody writes between two frames: it looks again and goes on.
                  a->Activate(TRUE, FALSE);
                  RECK2_CHECK(t, s.frame() == "a" && ran(Way::Native) == 3);

                  // A value lies elsewhere and is as large as before.
                  const void* const before = ByHand::ref[0];
                  RECK2_CHECK(t, before == condition->GetReadDataPtr());
                  reck2::own::Engine& engine = reck2::own::Access::engine(a->GetCKContext());
                  engine.scripts.nodes.settle(reck2::own::Access::id(condition), reck2::own::ValueKind::Sized);
                  RECK2_CHECK(t, s.frame() == "a" && ran(Way::Native) == 4 && asked == 1);
                  RECK2_CHECK(t, ByHand::ref[0] != before && ByHand::ref[0] == condition->GetReadDataPtr());

                  // Out of another script's block.
                  const auto by_outer = [](const CKBehaviorContext& c) -> int {
                      reck2::test::scenes.at(c.Context)->script->Execute(20.0f);
                      return CKBR_ACTIVATENEXTFRAME;
                  };
                  CKBehavior* const calls = s.make("Calls");
                  calls->SetFunction(by_outer);
                  outer->AddSubBehavior(calls);
                  s.runner->prepare();
                  s.log.clear();
                  outer->Activate(TRUE, FALSE);
                  calls->Activate(TRUE, FALSE);
                  outer->Execute(20.0f);
                  RECK2_CHECK(t, s.log == "a" && ran(Way::Nested) == 1 && ran(Way::Native) == 4);
                  outer->Activate(FALSE, FALSE);
                  RECK2_CHECK(t, s.frame() == "a" && ran(Way::Native) == 5);

                  // A value of another size: the code named the old one.
                  const CKWORD half = TRUE;
                  condition->SetValue(&half, sizeof half);
                  s.script->Execute(20.0f);
                  RECK2_CHECK(t, ran(Way::TakenOut) == 1);
                  RECK2_CHECK(t, s.frame() == "a" && asked == 2 && size == sizeof half && ran(Way::Native) == 6);

                  // An edit makes another instance.
                  s.context->DestroyObject(choice);
                  s.script->Execute(20.0f);
                  RECK2_CHECK(t, ran(Way::NotPacked) == 1);
                  RECK2_CHECK(t, s.frame() == "a" && asked == 3 && size == 0 && ran(Way::Native) == 7);

                  // What no body starts from: an output that is on, and is taken in that frame.
                  a->GetOutput(0)->Activate(TRUE);
                  RECK2_CHECK(t, s.frame() == "a" && ran(Way::NotAtRest) == 1);
                  RECK2_CHECK(t, s.runner->ran().size() == 1);  // of no script that never had any
                  RECK2_CHECK(t, s.frame() == "a");
              });

    suite.run("Which children are on is one word: a call out of printed code sees what that code switched on, and a "
              "snapshot of loose records, put back into packed ones, is what it goes on from",
              [](reck2::test::Suite& t) {
                  Scene s;
                  CKBehavior* const a = s.block("a");
                  CKBehavior* const b = s.block("b");
                  s.link(s.script->GetInput(0), a->GetInput(0), 0);
                  s.runner->use_printed([&](const auto& script, const reck2::blocks::Sites& sites, const std::string&, bool) {
                      ByHand::graph = sites.placement.graph(0);
                      for (const auto& child : script.compiled->code.bodies[0].children) {
                          const std::uint64_t bit = std::uint64_t{1} << (&child - script.compiled->code.bodies[0].children.data());
                          if (script.records.behaviors[child.behavior]->id == reck2::own::Access::id(a)) {
                              ByHand::behavior = child.behavior;
                              ByHand::bit = bit;
                              ByHand::output = sites.placement.port(script.compiled->source.behaviors[child.behavior].outputs[0]);
                          } else {
                              ByHand::wakes = bit;
                          }
                      }
                      return std::shared_ptr<const reck2::lean::native::Module>(std::shared_ptr<void>(), &ByHand::module);
                  });
                  bool seen = false;
                  s.during = [&](CKBehavior*) {
                      seen = a->IsActive() && b->IsActive() && (b->GetFlags() & CKBEHAVIOR_ACTIVE);
                      return CKBR_OK;
                  };
                  const auto natives = [&] {
                      return s.runner->ran().at("Script").by[static_cast<std::size_t>(reck2::lean::Way::Native)];
                  };
                  reck2::own::EngineSnapshots snapshots(*s.context);
                  reck2::own::EngineSnapshot loose, now;
                  s.start();
                  a->Activate(TRUE, FALSE);
                  s.script->ActivateInput(0, FALSE);
                  snapshots.take(loose);  // before the first pack
                  RECK2_CHECK(t, s.frame() == "a" && seen && natives() == 1);
                  RECK2_CHECK(t, !a->IsActive() && !b->IsActive() && !s.script->IsActive() && s.frame().empty());
                  RECK2_CHECK(t, !snapshots.put_back(loose));
                  snapshots.take(now);
                  RECK2_CHECK(t, !snapshots.compare(now, loose));
                  RECK2_CHECK(t, a->IsActive() && !b->IsActive() && s.script->IsActive());
                  seen = false;
                  RECK2_CHECK(t, s.frame() == "a" && seen && natives() == 2 && !s.script->IsActive());
                  ByHand::wakes = 0;
              });

    suite.run("A child two graphs list: what is on has one place, and both run by it, before their instances are packed too",
              [](reck2::test::Suite& t) {
                  Scene s;
                  CKBehavior* const a = s.block("a");
                  CKBehavior* const b = s.block("b");
                  s.start();
                  s.during = [](CKBehavior*) { return CKBR_ACTIVATENEXTFRAME; };
                  a->Activate(TRUE, FALSE);
                  RECK2_CHECK(t, s.frame() == "a");
                  const auto generic = [&] { return s.runner->driver().generic().executes(); };
                  RECK2_CHECK(t, generic() == 0);

                  CKBehavior* const other = s.make("Other");
                  other->UseGraph();
                  other->SetType(CKBEHAVIORTYPE_SCRIPT);
                  const auto at_once = [&] {  // without the next prepare()
                      s.log.clear();
                      s.script->Execute(20.0f);
                      return s.log;
                  };
                  RECK2_CHECK(t, other->AddSubBehavior(a) == CK_OK && s.script->GetSubBehaviorCount() == 2 && a->IsActive());
                  RECK2_CHECK(t, at_once() == "a" && generic() == 1);
                  RECK2_CHECK(t, s.frame() == "a" && a->IsActive() && !b->IsActive());
                  s.script->CreateInput(const_cast<char*>("More"));  // levels its list, and takes nothing from the parent's
                  RECK2_CHECK(t, s.frame() == "a" && a->IsActive());
                  s.log.clear();
                  other->Activate(TRUE, FALSE);
                  other->Execute(20.0f);
                  RECK2_CHECK(t, s.log == "a" && a->IsActive() && other->IsActive());

                  other->RemoveSubBehavior(a);
                  RECK2_CHECK(t, a->IsActive() && s.frame() == "a");
                  b->Activate(TRUE, FALSE);
                  const std::uint64_t before = generic();
                  s.script->CreateInput(const_cast<char*>("Again"));  // has it again from here on, and a body
                  const std::string both = s.frame();
                  RECK2_CHECK(t, both.size() == 2 && a->IsActive() && b->IsActive() && generic() == before);

                  other->AddSubBehavior(a);  // to another graph, the way round that leaves both lists for a while
                  s.script->RemoveSubBehavior(a);
                  RECK2_CHECK(t, a->IsActive() && s.frame() == "b");
                  s.log.clear();
                  other->Execute(20.0f);
                  RECK2_CHECK(t, s.log == "a" && a->IsActive());

                  // An edit of a graph that is not the parent takes nothing from under the parent's body.
                  CKBehavior* const c = s.block("c");
                  CKBehavior* const idle = s.make("Idle");
                  idle->UseGraph();
                  s.script->RemoveSubBehavior(c);
                  RECK2_CHECK(t, idle->AddSubBehavior(c) == CK_OK && s.script->AddSubBehavior(c) == CK_OK);
                  c->Activate(TRUE, FALSE);
                  const std::uint64_t bodies = generic();
                  RECK2_CHECK(t, s.frame().size() == 2 && generic() == bodies);
                  idle->CreateInput(const_cast<char*>("In"));
                  RECK2_CHECK(t, s.frame().size() == 2 && c->IsActive() && generic() == bodies);
                  c->Activate(FALSE, FALSE);
                  RECK2_CHECK(t, s.frame() == "b" && !c->IsActive());
              });

    return suite.finish();
}
