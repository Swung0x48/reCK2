// Scripts of the classes on compiled code (blocks/runner.hpp): what a runner owes CK around every run, and the writes
// into the scheduler's state it is not told of or that come from the wrong side. That whole games run as they should is
// the player's gate.

#include <algorithm>
#include <functional>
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

using reck2::test::Phase;
using reck2::test::Scene;

namespace {

const CKGUID BinarySwitch(0xeb506901, 0x984afccc);
const CKGUID SwitchOnMessage(0x1bb23f1d, 0x17ff14b9);

// What the message manager calls.
struct Receiver : CKBeObject {
    using CKBeObject::AddLastFrameMessage;
    using CKBeObject::RemoveAllLastFrameMessage;
};

// What stands in for the printed code of a script in which one block is on for good.
struct ByHand {
    static inline std::uint32_t graph = 0, queue = 0, output = 0;  // where its state, its stack and the block's output lie
    static inline std::uint32_t behavior = 0;            // the block's number
    static inline std::uint32_t child = 0;               // its place among the children
    static inline bool faults = false;                   // instead of the call
    static inline std::function<void()> site;            // instead of the call: what a site does that opens output 0 first
    static inline std::uint64_t bit = 0;                 // as a child
    static inline std::uint64_t wakes = 0;               // other children, switched on before it runs
    static inline std::uint32_t opens = 0;               // an output of the script that it opens; 0: none
    static inline const void* const* ref = nullptr;            // Frame::ref of the last run
    static bool run(const reck2::lean::native::Frame& f) {
        namespace native = reck2::lean::native;
        native::Header& h = native::at<native::Header>(f.scratch, native::HeaderAt);
        native::Graph& g = native::own_state<native::Graph>(f.s, graph);
        native::save(g, native::at<native::Queue>(f.scratch, queue), g.active | wakes, 0, 0, 0, 0, 0);
        h.at = behavior;
        ref = f.ref;
        if (faults)
            *static_cast<volatile int*>(nullptr) = 0;
        if (site) {
            h.opened = 1;
            site();
            return f.host->left(0, child, h.opened, true);  // whatever happened to it, it asks to be run again
        }
        const bool again = f.host->call(behavior);
        if (h.changed != 0)
            return f.host->left(0, child, 0, again);
        native::own_state<std::uint32_t>(f.s, output) = 0;
        if (opens != 0)
            native::own_state<std::uint32_t>(f.s, opens) = native::PortOn;
        g.active = again ? bit : 0;
        return again;
    }
    static inline const reck2::lean::native::Code code{{}, run, [] {}};

    // It is that of `block` in every script called Script.
    static reck2::blocks::GraphRunner::FindPrinted find(CKBehavior* block) {
        return [block](const auto& script, const reck2::blocks::Sites& sites, const std::string& name) -> const reck2::lean::native::Code* {
            const auto& children = script.compiled->outline.graphs[0].children;
            const auto at = std::ranges::find_if(children, [&](const auto& c) {
                return script.records.behaviors[c.behavior]->id == reck2::own::Access::id(block);
            });
            if (name != "Script" || at == children.end())
                return nullptr;
            behavior = at->behavior;
            child = static_cast<std::uint32_t>(at - children.begin());
            bit = std::uint64_t{1} << child;
            graph = sites.placement.graph(0);
            queue = script.compiled->outline.layout.queues[0];
            output = sites.placement.port(script.compiled->source.behaviors[behavior].outputs[0]);
            return &code;
        };
    }
};

}  // namespace

int main() {
    reck2::test::Suite suite;

    suite.run("A large graph: shared sources, duplicate targets, delayed and external wakes", [](reck2::test::Suite& t) {
        for (const unsigned count : {65u, 257u}) {
            Scene s;
            s.runner->driver().set_check(1);
            CKBehavior* const idle = s.block("i");
            for (unsigned i = 0; i < count - 3; ++i)
                s.block("x");
            CKBehavior* const a = s.block("a");
            CKBehavior* const b = s.block("b");
            s.link(s.script->GetInput(0), a->GetInput(0), 0);
            s.link(s.script->GetInput(0), b->GetInput(0), 2);
            CKBehaviorLink* const link = s.link(idle->GetOutput(0), b->GetInput(0), 0);
            s.link(idle->GetOutput(0), b->GetInput(0), 0);
            s.start();
            RECK2_CHECK(t, s.frame() == "a");
            RECK2_CHECK(t, s.frame().empty());
            RECK2_CHECK(t, s.frame() == "b");
            s.script->Activate(TRUE, FALSE);
            idle->ActivateOutput(0);
            RECK2_CHECK(t, s.frame() == "b" && !idle->IsOutputActive(0));
            const auto& work = s.runner->driver().generic();
            RECK2_CHECK(t, work.sources == 5 && work.children == 0 && work.probes == 1);
            RECK2_CHECK(t, work.words == 3 && work.not_ready == 1 && work.refused == 0 && work.delays == 2 && work.bulk == 1);
            // Start with work in every word at once. Use the graph's order after CK sorted its children.
            s.runner->driver().set_check(0);
            s.script->Activate(TRUE, FALSE);
            std::string expected;
            for (int i = 0; i < s.script->GetSubBehaviorCount(); ++i) {
                CKBehavior* const child = s.script->GetSubBehavior(i);
                if (child != idle) {
                    child->Activate(TRUE, FALSE);
                    expected += child->GetName();
                }
            }
            RECK2_CHECK(t, s.frame() == expected && !s.script->IsActive());

            // A child input used as a source requires the general scan. Pop still uses the index.
            RECK2_CHECK(t, link->SetInBehaviorIO(idle->GetInput(0)) == CK_OK);
            s.runner->driver().set_check(1);
            const auto before = work;
            s.script->Activate(TRUE, FALSE);
            idle->ActivateInput(0);
            RECK2_CHECK(t, s.frame() == "b" && !idle->IsInputActive(0));
            const auto scan = work - before;
            RECK2_CHECK(t, scan.sources == 4 && scan.children == count && scan.words == 0 && scan.probes == 1);
            RECK2_CHECK(t, s.runner->driver().counts().disagreements == 0);
        }
    });

    suite.run("Delay and output positions survive interruption, reset and restore", [](reck2::test::Suite& t) {
        Scene s;
        CKBehavior* const a = s.block("a");
        CKBehavior* const b = s.block("b");
        for (int i = 0; i < 64; ++i) {
            s.script->CreateInput(const_cast<char*>("In"));
            a->CreateOutput(const_cast<char*>("Out"));
            s.link(a->GetOutput(i), b->GetInput(0), 1);
        }
        s.link(s.script->GetInput(64), a->GetInput(0), 0);
        auto* const last = s.link(a->GetOutput(64), b->GetInput(0), 3);
        s.during = [a](CKBehavior* block) {
            if (block == a) {
                a->ActivateOutput(0, FALSE);
                a->ActivateOutput(64);
            }
            return CKBR_OK;
        };
        s.start();
        s.script->ActivateInput(64);
        RECK2_CHECK(t, s.frame() == "a" && !s.script->IsInputActive(64) && last->GetActivationDelay() == 2);
        reck2::own::EngineSnapshots snapshots(*s.context);
        reck2::own::EngineSnapshot saved;
        snapshots.take(saved);
        s.script->Reset();
        RECK2_CHECK(t, !last->IsActivationPending() && !snapshots.put_back(saved));
        RECK2_CHECK(t, s.frame().empty() && s.frame().empty() && s.frame() == "b");
        s.start();
        s.script->ActivateInput(64);
        s.runner->driver().set_check(1);
        s.runner->driver().set_leave_every(2);
        RECK2_CHECK(t, s.frame() == "a" && last->IsActivationPending() && !a->IsOutputActive(64));
        RECK2_CHECK(t, s.runner->driver().generic().written_out == 1);
        a->GetOutput(64)->Activate();
        RECK2_CHECK(t, s.frame().empty() && !a->IsOutputActive(64) && last->GetActivationDelay() == 1);
        RECK2_CHECK(t, s.runner->driver().counts().disagreements == 0);
    });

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

    suite.run("The table of changes: edits before passes, each at its time; its texts have what is applied or due",
              [](reck2::test::Suite& t) {
                  using namespace reck2::blocks;
                  using Is = Outcome::Is;
                  Scene s(false);
                  CKContext& c = *s.context;
                  Changes changes;
                  std::string ran;
                  Is file = Is::NotApplicable;
                  changes.add({"left out", "", LeaveOut{"Other*"}});
                  changes.add({"a", "1", Edit{Edit::When::Composition, [&](CKContext&, const std::string& name) { ran += "a" + name; return Outcome{Is::Applied}; }}});
                  changes.add({"b", "", Edit{Edit::When::File, [&](CKContext&, const std::string&) { ran += "b"; return Outcome{file}; }}});
                  changes.add({"c", "", Edit{Edit::When::Level, [&](CKContext&, const std::string&) { ran += "c"; return Outcome{Is::Refused, "why"}; }}});
                  changes.add({"d", "", Edit{Edit::When::Level, [&](CKContext&, const std::string&) { ran += "d"; return Outcome{}; }}, false});
                  RECK2_CHECK(t, changes.edits() == "a(1), b, c" && changes.passes() == "left out" && changes.rows()[0].name == "a");
                  changes.choose("left out", false);
                  RECK2_CHECK(t, changes.passes() == "left out");  // one pass alone cannot be taken away
                  changes.choose("b", false);
                  RECK2_CHECK(t, changes.edits() == "a(1), c");
                  changes.choose("b", true);
                  RECK2_CHECK(t, changes.file_loaded(c).empty() && ran.empty());  // the composition is not there yet
                  RECK2_CHECK(t, changes.composition_loaded(c, "f").empty() && ran == "afb");
                  RECK2_CHECK(t, changes.rows()[1].outcome.is == Is::Due);
                  file = Is::Applied;
                  changes.file_loaded(c);
                  file = Is::NotApplicable;
                  changes.file_loaded(c);
                  RECK2_CHECK(t, ran == "afbbb" && changes.rows()[1].outcome.is == Is::Applied);
                  RECK2_CHECK(t, changes.before_level(c) == "c: why\n" && ran == "afbbbc" && changes.edits() == "a(1), b");
              });

    suite.run("Passes: another function for the blocks of a kind and no run of a script, and neither is written into the graph",
              [](reck2::test::Suite& t) {
                  using namespace reck2::blocks;
                  Phase s;
                  CKContext& c = *s.context;
                  Changes changes, none;
                  changes.add({"Switch", "pass on", StandIn{BinarySwitch, reck2::test::pass_on, {"Script"}}});
                  none.add({"Switch", "", StandIn{CKGUID(1, 2), reck2::test::pass_on}});
                  RECK2_CHECK(t, s.runner->use_passes(none).starts_with("Switch: ") && !s.runner->changes() && none.passes() == "none");
                  RECK2_CHECK(t, s.runner->use_passes(changes).empty() && s.runner->changes() == &changes);
                  CKBehavior* const own = s.make("Switch");
                  own->InitFromGuid(BinarySwitch);
                  s.script->AddSubBehavior(own);
                  s.link(s.script->GetInput(0), own->GetInput(0), 0);
                  const CKBEHAVIORFCT before = own->GetFunction();
                  changes.composition_loaded(c, "");
                  s.start();
                  RECK2_CHECK(t, s.frame() == own->GetName() && own->GetFunction() == before);

                  Changes left;
                  left.add({"Scr*", "", LeaveOut{"Scr*"}});
                  Phase other;
                  other.block("a");
                  other.link(other.script->GetInput(0), other.script->GetSubBehavior(0)->GetInput(0), 0);
                  other.runner->use_passes(left);
                  left.composition_loaded(*other.context, "");
                  other.start();
                  RECK2_CHECK(t, other.frame().empty() && other.script->IsActive());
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

                  const reck2::blocks::GraphRunner::FindPrinted find = ByHand::find(a);
                  int asked = 0;
                  std::uint32_t size = 0;  // of the condition, as the code would have it
                  s.runner->use_printed([&](const auto& script, reck2::blocks::Sites& sites, const std::string& name) {
                      if (name == "Script") {
                          ++asked;
                          size = sites.placement.sites.empty() ? 0 : sites.placement.sites.begin()->second.in[0].place.size;
                      }
                      return find(script, sites, name);
                  });
                  s.during = [](CKBehavior*) { return CKBR_ACTIVATENEXTFRAME; };
                  const auto ran = [&](Way way) {
                      const auto& [first, edited] = s.runner->ran().at("Script");
                      return first.by[static_cast<std::size_t>(way)] + edited.by[static_cast<std::size_t>(way)];
                  };

                  s.start();
                  a->Activate(TRUE, FALSE);
                  s.script->ActivateInput(0, FALSE);
                  RECK2_CHECK(t, s.frame() == "a" && s.frame() == "a" && a->IsActive() && s.script->IsActive());
                  RECK2_CHECK(t, asked == 1 && size == sizeof(CKBOOL) && ran(Way::Native) == 2);
                  const auto interpreted = [&] { return s.runner->driver().interpreted().instances; };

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
                  const std::uint64_t before_outer = interpreted();  // of `outer`, which has no printed code
                  outer->Activate(TRUE, FALSE);
                  calls->Activate(TRUE, FALSE);
                  outer->Execute(20.0f);
                  RECK2_CHECK(t, s.log == "a" && ran(Way::Nested) == 1 && ran(Way::Native) == 4);
                  RECK2_CHECK(t, interpreted() == before_outer + 1);  // the first that something else ran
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
                  // The first output lies more than a small block behind the script's flags and before the masks.
                  while (s.script->GetInputCount() < 63)
                      s.script->CreateInput(const_cast<char*>("In"));
                  while (s.script->GetOutputCount() < 63)
                      s.script->CreateOutput(const_cast<char*>("Out"));
                  s.runner->use_printed([find = ByHand::find(a)](const auto& script, auto& sites, const auto& name) {
                      const auto* const code = find(script, sites, name);
                      ByHand::wakes = ByHand::bit ^ 3;  // of two children
                      const reck2::own::Node& root = *script.records.behaviors[0];
                      ByHand::opens = static_cast<std::uint32_t>(reinterpret_cast<const std::byte*>(root.output(0)) - root.memory.get());
                      return code;
                  });
                  bool seen = false;
                  s.during = [&](CKBehavior*) {
                      seen = a->IsActive() && b->IsActive() && (b->GetFlags() & CKBEHAVIOR_ACTIVE);
                      return CKBR_OK;
                  };
                  const auto natives = [&] {
                      return s.runner->ran().at("Script").first.by[static_cast<std::size_t>(reck2::lean::Way::Native)];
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
                  // That code marks nothing itself: the script's records were marked when it ran again after the copy.
                  RECK2_CHECK(t, s.script->IsOutputActive(0) && !snapshots.unmarked());
                  RECK2_CHECK(t, !snapshots.put_back(now) && !s.script->IsOutputActive(0) && a->IsActive() && !b->IsActive());
                  RECK2_CHECK(t, s.frame() == "a" && natives() == 3 && s.script->IsOutputActive(0) && !snapshots.unmarked());
                  // Somebody else's write without a mark is found, in a script that has not run since the copy.
                  snapshots.take(now);
                  const auto& engine = reck2::own::Access::engine(a->GetCKContext());
                  const std::uint32_t& port = *engine.scripts.nodes.find(reck2::own::Access::id(s.script))->output(0);
                  const_cast<std::uint32_t&>(port) = 0;
                  RECK2_CHECK(t, snapshots.unmarked());
                  ByHand::wakes = 0;
                  ByHand::opens = 0;
              });

    suite.run("Printed code is left when its script is written or edited under it, when a test says so and at a fault: the "
              "rest of the frame is generic code, and the next frame is printed again",
              [](reck2::test::Suite& t) {
                  struct Left {
                      Scene s{false};
                      CKBehavior* a = s.block("a");
                      CKBehavior* b = s.block("b");  // which that code knows nothing of

                      explicit Left(std::uint64_t every = 0) {
                          s.link(s.script->GetInput(0), a->GetInput(0), 0);
                          s.link(a->GetOutput(0), b->GetInput(0), 0);
                          s.runner->use_printed(ByHand::find(a));
                          s.runner->force_leave_every(every);
                      }
                      std::string frame() {
                          s.start();
                          s.script->ActivateInput(0, FALSE);
                          a->Activate(TRUE, FALSE);
                          return s.frame();
                      }
                      std::uint64_t left() const { return ran().first.left + ran().edited.left; }
                      std::uint64_t printed(bool edited) const {
                          const reck2::lean::Ran& of = edited ? ran().edited : ran().first;
                          return of.by[static_cast<std::size_t>(reck2::lean::Way::Native)];
                      }
                      const reck2::blocks::GraphRunner::Runs& ran() const { return s.runner->ran().at("Script"); }
                      std::uint64_t interpreted() const { return s.runner->driver().interpreted().instances; }
                  };
                  Left never;
                  RECK2_CHECK(t, never.frame() == "a" && never.left() == 0 && never.printed(false) == 1 && never.interpreted() == 0);
                  Left forced(2);
                  RECK2_CHECK(t, forced.frame() == "a" && forced.frame() == "ab" && forced.frame() == "a" && forced.frame() == "ab");
                  RECK2_CHECK(t, forced.left() == 2 && forced.printed(false) == 4 && forced.interpreted() == 1 && !forced.s.script->IsActive());

                  Left written;
                  written.s.during = [&](CKBehavior* block) {
                      if (block == written.a)
                          written.s.script->Activate(TRUE, TRUE);  // with a reset: all it had switched on is off
                      return CKBR_OK;
                  };
                  written.frame();
                  RECK2_CHECK(t, written.left() == 1 && written.printed(false) == 1 && written.interpreted() == 1);
                  written.s.during = nullptr;
                  RECK2_CHECK(t, written.frame() == "a" && written.left() == 1 && written.printed(false) == 2);

                  Left edited;
                  CKBehavior* const c = edited.s.block("c");
                  edited.s.during = [&](CKBehavior* block) {
                      if (block == edited.a)
                          edited.s.link(edited.b->GetOutput(0), c->GetInput(0), 0);
                      return CKBR_OK;
                  };
                  RECK2_CHECK(t, edited.frame() == "abc" && edited.left() == 1);  // the new link counts at once
                  edited.s.during = nullptr;
                  RECK2_CHECK(t, edited.frame() == "a" && edited.printed(false) == 1 && edited.printed(true) == 1);

#if defined(_MSC_VER)  // where a fault can be caught
                  Left broken;
                  ByHand::faults = true;
                  RECK2_CHECK(t, broken.frame().empty() && broken.left() == 1 && !broken.a->IsActive() && !broken.s.script->IsActive());
                  ByHand::faults = false;
                  RECK2_CHECK(t, broken.frame() == "a" && broken.left() == 1 && broken.printed(false) == 2);
#endif
              });

    suite.run("a script reset from inside a site stays off, block and outputs", [](reck2::test::Suite& t) {
        Scene s(false);
        CKBehavior* const own = s.make("Switch");
        own->InitFromGuid(BinarySwitch);
        s.script->AddSubBehavior(own);
        CKBehavior* const b = s.block("b");
        s.link(s.script->GetInput(0), own->GetInput(0), 0);
        s.link(own->GetOutput(0), b->GetInput(0), 0);
        // Of an operation's value the code asks CK, so it looks for a write afterwards.
        auto* const op = static_cast<CKParameterOperation*>(s.context->CreateObject(CKCID_PARAMETEROPERATION));
        op->Reconstruct(nullptr, CKGUID(0x5e1f, 2), CKPGUID_BOOL, CKPGUID_NONE, CKPGUID_NONE);
        s.script->AddParameterOperation(op);
        own->GetInputParameter(0)->SetDirectSource(op->GetOutParameter());
        s.runner->use_printed(ByHand::find(own));
        for (const bool reset : {false, true}) {
            ByHand::site = [&] {
                s.script->Activate(reset, TRUE);
                s.script->ActivateInput(0, FALSE);
            };
            s.start();
            s.script->ActivateInput(0, FALSE);
            own->Activate(TRUE, FALSE);
            RECK2_CHECK(t, s.frame().empty() && !own->IsActive() && !own->IsOutputActive(0) && !s.script->IsActive());
        }
        ByHand::site = nullptr;
        RECK2_CHECK(t, s.runner->ran().at("Script").first.left == 2);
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

    suite.run("A script that only waits for a message is not visited before one is delivered", [](reck2::test::Suite& t) {
        Phase s;
        for (int i = 0; i < 64; ++i)
            s.block("idle");
        CKBehavior* const waits = s.make("Switch");
        waits->InitFromGuid(SwitchOnMessage);
        waits->SetPriority(-1);
        s.script->AddSubBehavior(waits);
        for (int i = 0; i < waits->GetInputParameterCount(); ++i) {
            CKParameterLocal* const type = s.script->CreateLocalParameter(const_cast<char*>("Type"), CKPGUID_MESSAGE);
            const int number = 3 + i;
            type->SetValue(&number);
            waits->GetInputParameter(i)->SetDirectSource(type);
        }
        CKBehavior* const next = s.block("n");
        s.link(s.script->GetInput(0), waits->GetInput(0), 0);
        s.link(waits->GetOutput(0), next->GetInput(0), 0);
        s.start();
        for (int i = 0; i < 5; ++i)
            RECK2_CHECK(t, s.frame().empty() && waits->IsActive());

        CKMessage message(s.context.get());
        message.SetMsgType(3);
        (s.owner->*&Receiver::AddLastFrameMessage)(&message);
        RECK2_CHECK(t, s.runner->slept() == 4 && s.frame() == "n");
        (s.owner->*&Receiver::RemoveAllLastFrameMessage)();
        RECK2_CHECK(t, s.frame().empty() && s.frame().empty());
        waits->ActivateInput(1);  // Off
        RECK2_CHECK(t, s.runner->slept() == 5 && s.frame().empty() && !waits->IsActive() && !s.script->IsActive());
    });

    suite.run("A script that only waits for a link's delay runs in the frame it is due, whoever looks or writes meanwhile",
              [](reck2::test::Suite& t) {
                  // What somebody does to it before frame 3.
                  const std::function<void(CKBehavior*, CKBehaviorLink*)> acts[] = {
                      [](CKBehavior*, CKBehaviorLink*) {},
                      [&t](CKBehavior*, CKBehaviorLink* l) { RECK2_CHECK(t, l->GetActivationDelay() == 4); },
                      [](CKBehavior*, CKBehaviorLink* l) { l->SetActivationDelay(2); },
                      [](CKBehavior* script, CKBehaviorLink*) { script->ActivateInput(0); },
                      [](CKBehavior* script, CKBehaviorLink*) { script->CreateInput(const_cast<char*>("Another")); },
                      [](CKBehavior* script, CKBehaviorLink*) { script->Activate(FALSE, FALSE); },
                      [](CKBehavior* script, CKBehaviorLink*) { script->ModifyFlags(CKBEHAVIOR_DEACTIVATENEXTFRAME, 0); },
                  };
                  for (const auto& act : acts) {
                      Phase sleeps;
                      Scene runs;  // Executed every frame
                      const auto build = [](Scene& s) {
                          CKBehavior* const a = s.block("a");
                          CKBehavior* const b = s.block("b");
                          s.link(s.script->GetInput(0), a->GetInput(0), 0);
                          CKBehaviorLink* const l = s.link(a->GetOutput(0), b->GetInput(0), 7);
                          s.start();
                          return l;
                      };
                      CKBehaviorLink* const first = build(sleeps);
                      CKBehaviorLink* const second = build(runs);
                      for (int i = 0; i < 12; ++i) {
                          if (i == 3) {
                              act(sleeps.script, first);
                              act(runs.script, second);
                              if (runs.script->GetFlags() & CKBEHAVIOR_DEACTIVATENEXTFRAME)
                                  runs.script->Activate(FALSE, FALSE);
                          }
                          const std::string ran = sleeps.frame();
                          RECK2_CHECK(t, ran == runs.frame());
                      }
                      RECK2_CHECK(t, first->GetActivationDelay() == second->GetActivationDelay());
                      RECK2_CHECK(t, sleeps.runner->slept() > 0);
                  }
              });

    return suite.finish();
}
