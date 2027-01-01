// Snapshots of what reCK2 owns of a context (own/engine_snapshot.hpp): scripts run on after a restore as they ran the
// first time, and a snapshot goes back to what it was taken from or not at all.

#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../src/classes/access.hpp"
#include "CKAll.h"
#include "reck2/ck/context.hpp"
#include "reck2/own/engine_snapshot.hpp"
#include "script_scene.hpp"
#include "test.hpp"

using reck2::own::Access;
using reck2::own::EngineSnapshot;
using reck2::own::EngineSnapshots;
using reck2::test::Scene;

namespace {

const CKGUID CounterBlock(0x998f000f, 0xf000f899);

// Two scripts that count to 4, a step every third frame, then a block that stays on for a second frame. Each call of a
// block makes a text longer.
struct Counting : Scene {
    struct Script {
        CKBehavior* script;
        CKBehavior* counter;
        CKParameterLocal* text;
    };
    std::vector<Script> scripts;
    EngineSnapshots snapshots{*context};

    explicit Counting(bool kernels) : Scene(kernels) {
        CKBehavior* const first = script;
        scripts.push_back(count());
        script = make("Second");
        script->UseGraph();
        script->SetType(CKBEHAVIORTYPE_SCRIPT);
        script->CreateInput(const_cast<char*>("In"));
        scripts.push_back(count());
        script = first;
        during = [this](CKBehavior* b) {
            const Script& s = b->GetParent() == scripts[0].script ? scripts[0] : scripts[1];
            int n = 0;
            s.counter->GetOutputParameterValue(0, &n);
            log += std::to_string(n);
            const std::string longer = text(s) + std::string(40, '.');
            s.text->SetValue(longer.c_str(), static_cast<int>(longer.size() + 1));
            return longer.size() == 200 ? CKBR_ACTIVATENEXTFRAME : CKBR_OK;
        };
    }
    Script count() {
        CKBehavior* const counter = make("Counter");
        counter->InitFromGuid(CounterBlock);
        script->AddSubBehavior(counter);
        for (const int value : {4, 1, 1}) {  // how far, from where, by how much
            auto* const p = static_cast<CKParameterLocal*>(context->CreateObject(CKCID_PARAMETERLOCAL));
            p->SetGUID(CKPGUID_INT);
            p->SetValue(&value);
            counter->GetInputParameter(script->GetLocalParameterCount())->SetDirectSource(p);
            script->AddLocalParameter(p);
        }
        CKBehavior* const step = block("s");
        CKBehavior* const end = block("e");
        link(script->GetInput(0), counter->GetInput(0), 0);
        link(counter->GetOutput(1), step->GetInput(0), 0);
        link(step->GetOutput(0), counter->GetInput(1), 3);
        link(counter->GetOutput(0), end->GetInput(0), 0);
        auto* const text = static_cast<CKParameterLocal*>(context->CreateObject(CKCID_PARAMETERLOCAL));
        text->SetGUID(CKPGUID_STRING);
        script->AddLocalParameter(text);
        return {script, counter, text};
    }
    static std::string text(const Script& s) {
        const auto* const at = static_cast<const char*>(s.text->GetReadDataPtr());
        return at ? at : "";
    }
    void start() {
        for (const Script& s : scripts) {
            s.script->Activate(TRUE, FALSE);
            s.script->ActivateInput(0);
        }
    }
    // What the next frames show.
    std::string run(int frames) {
        std::string all;
        for (int i = 0; i < frames; ++i) {
            for (const Script& s : scripts) {
                script = s.script;
                all += frame();
                all += (s.script->IsActive() ? "," : "-") + std::to_string(text(s).size());
            }
            all += ' ';
        }
        return all;
    }
};

}  // namespace

int main() {
    reck2::test::Suite suite;

    suite.run("Scripts run on after a restore as they did: loose records, a link that waits, a block that is on, a text that grew",
              [](reck2::test::Suite& t) {
                  for (const bool kernels : {false, true}) {
                      Counting s(kernels);
                      s.start();
                      EngineSnapshot loose, waiting, on, now;
                      s.snapshots.take(loose);  // before the first pack
                      const std::string first = s.run(5);
                      s.snapshots.take(waiting);
                      const std::string second = s.run(8);
                      s.snapshots.take(on);
                      const std::string last = s.run(4);
                      RECK2_CHECK(t, first.ends_with(",80 ") && second.ends_with(",200 ") && last.ends_with("-240 "));

                      const auto compiled = s.runner->driver().counts().batch;
                      const auto filled = kernels ? s.runner->kernels()->counts().filled : 0;
                      const std::pair<const EngineSnapshot*, std::string> all[] = {
                          {&waiting, second + last}, {&on, last}, {&loose, first + second + last}, {&on, last}};
                      for (const auto& [from, then] : all) {
                          s.snapshots.take(now);
                          RECK2_CHECK(t, s.snapshots.compare(now, *from));
                          RECK2_CHECK(t, !s.snapshots.put_back(*from));
                          s.snapshots.take(now);
                          RECK2_CHECK(t, !s.snapshots.compare(now, *from));
                          RECK2_CHECK(t, s.run(static_cast<int>(std::ranges::count(then, ' '))) == then);
                      }
                      RECK2_CHECK(t, s.runner->driver().counts().batch == compiled);
                      RECK2_CHECK(t, (s.runner->driver().calls().kernels > 0) == kernels);
                      RECK2_CHECK(t, !kernels || (filled > 0 && s.runner->kernels()->counts().filled == filled &&
                                                  s.runner->kernels()->stale().empty()));
                  }
              });

    suite.run("A snapshot of a script that was edited since is refused, and nothing is written", [](reck2::test::Suite& t) {
        Counting s(true);
        s.start();
        s.run(2);
        EngineSnapshot old, before, after;
        s.snapshots.take(old);
        s.run(3);
        s.scripts[1].counter->SetPriority(3);
        s.snapshots.take(before);
        const std::optional<std::string> why = s.snapshots.check(old);
        RECK2_CHECK(t, why && why->find("Second") != std::string::npos);
        RECK2_CHECK(t, s.snapshots.put_back(old) == why);
        s.snapshots.take(after);
        RECK2_CHECK(t, !s.snapshots.compare(before, after));
        s.context->DestroyObject(s.scripts[1].script);
        RECK2_CHECK(t, s.snapshots.check(before).has_value());
    });

    suite.run("A value outside the scripts that was made again is found by its CK_ID; one that is gone is a reason to refuse",
              [](reck2::test::Suite& t) {
                  using namespace reck2::own;
                  using namespace reck2::program;
                  Scripts s;
                  ScriptSnapshots snapshots(s);
                  const auto cell = [&s](std::uint8_t byte) {
                      const ParamId p = s.module.new_param(ParamClass::Out, {1, 2}, std::nullopt);
                      s.module.param_mut(p)->object_id = 70;
                      s.nodes.add(s.module, p);
                      s.nodes.settle(p, ValueKind::Fixed);
                      s.nodes.resize(p, 4);
                      reck2::state::write(s.nodes.value(p)->data() + 3, byte);
                      return p;
                  };
                  const ParamId first = cell(7);
                  ScriptSnapshot from;
                  snapshots.take(from);
                  s.module.free_entry(first);
                  s.nodes.remove(first);
                  const std::optional<Difference> gone = snapshots.put_back(from);
                  RECK2_CHECK(t, gone && gone->what == Difference::What::Gone && gone->object == 70);
                  const ParamId again = cell(8);
                  ScriptSnapshot now;
                  snapshots.take(now);
                  const std::optional<Difference> other = ScriptSnapshots::compare(from, now);
                  RECK2_CHECK(t, other && other->what == Difference::What::State && other->object == 70 && other->byte == 3);
                  RECK2_CHECK(t, !snapshots.put_back(from, [&](std::uint32_t id) { return id == 70 ? again : ParamId{}; }));
                  RECK2_CHECK(t, s.nodes.value(again)->data()[3] == 7);
                  snapshots.take(now);
                  RECK2_CHECK(t, !ScriptSnapshots::compare(from, now));
              });

    suite.run("A copy takes what was written through a door; a second look finds what went around it",
              [](reck2::test::Suite& t) {
                  Counting s(true);
                  s.start();
                  s.run(4);
                  const auto& nodes = Access::engine(s.context.get()).scripts.nodes;
                  const auto parameter = Access::id(s.scripts[0].script->GetLocalParameter(0));
                  EngineSnapshot before, after;
                  s.snapshots.take(before);
                  const int changed = 5;
                  s.scripts[0].script->GetLocalParameter(0)->SetValue(&changed);
                  s.snapshots.take(after);
                  RECK2_CHECK(t, s.snapshots.compare(before, after));
                  RECK2_CHECK(t, !s.snapshots.put_back(before) && nodes.value(parameter)->data()[0] == 4);
                  RECK2_CHECK(t, !s.snapshots.unmarked());
                  const_cast<std::uint8_t*>(nodes.value(parameter)->data())[0] = 5;
                  RECK2_CHECK(t, s.snapshots.unmarked());
                  s.snapshots.take(after);
                  RECK2_CHECK(t, !s.snapshots.compare(before, after));
                  s.snapshots.look_at_all();
                  s.snapshots.take(after);
                  RECK2_CHECK(t, s.snapshots.compare(before, after));
                  RECK2_CHECK(t, !s.snapshots.put_back(before) && nodes.value(parameter)->data()[0] == 4);
              });

    suite.run("Whether a parameter is enabled comes back, also entry by entry, and is compared",
              [](reck2::test::Suite& t) {
                  Counting s(true);
                  const auto create = [&] { return s.context->CreateObject(CKCID_PARAMETERIN, const_cast<char*>("other")); };
                  CKParameterIn* const in = s.scripts[0].counter->GetInputParameter(0);
                  CKParameterLocal* const local = s.scripts[0].script->GetLocalParameter(0);
                  EngineSnapshot before, after;
                  s.snapshots.take(before);
                  for (const bool by_entry : {false, true}) {
                      if (by_entry)
                          create();  // the lists of the snapshot no longer fit
                      for (const int which : {0, 1}) {
                          which ? local->Enable(FALSE) : in->Enable(FALSE);
                          s.snapshots.take(after);
                          const std::optional<std::string> why = s.snapshots.compare(before, after);
                          RECK2_CHECK(t, why && why->starts_with(which ? "parameter" : "input parameter"));
                          RECK2_CHECK(t, !s.snapshots.put_back(before) && in->IsEnabled() && local->IsEnabled());
                      }
                  }
              });

    suite.run("The frame record comes back with its order and with the entry whose requests cancel out",
              [](reck2::test::Suite& t) {
                  Scene s;
                  EngineSnapshots snapshots(*s.context);
                  CKBehaviorManager& manager = *s.context->GetBehaviorManager();
                  const auto object = [&s](CK_ID id) { return reck2::ck::context_of(*s.context).world_object(id); };
                  const auto table = [&manager] {
                      std::vector<std::pair<CK_ID, int>> list;
                      for (BeObjectTableIt i = manager.m_BeObjectNextFrame.Begin(); i != manager.m_BeObjectNextFrame.End(); ++i)
                          list.emplace_back(i.GetKey(), *i);
                      return list;
                  };
                  manager.AddObject(object(901));
                  // Two of one bucket, the second with as many requests to come as to go.
                  manager.AddObjectNextFrame(object(900 + 512));
                  manager.AddObjectNextFrame(object(900));
                  manager.RemoveObjectNextFrame(object(900));
                  const auto before = table();
                  RECK2_CHECK(t, before.size() == 2 && before[0].second + before[1].second == 1);
                  EngineSnapshot from, now;
                  snapshots.take(from);
                  manager.ManageObjectsActivity();
                  RECK2_CHECK(t, manager.GetObjectsCount() == 3 && table().empty());
                  snapshots.take(now);
                  RECK2_CHECK(t, snapshots.compare(from, now) == "the frame record differs");
                  RECK2_CHECK(t, !snapshots.put_back(from) && table() == before && manager.GetObjectsCount() == 1);
                  manager.ManageObjectsActivity();
                  RECK2_CHECK(t, manager.GetObjectsCount() == 3);
              });

    suite.run("An address is left alone, and named", [](reck2::test::Suite& t) {
        Scene s;
        EngineSnapshots snapshots(*s.context);
        auto* const p = static_cast<CKParameterLocal*>(s.context->CreateObject(CKCID_PARAMETERLOCAL));
        p->SetGUID(CKPGUID_POINTER);
        s.script->AddLocalParameter(p);
        EngineSnapshot from;
        snapshots.take(from);
        RECK2_CHECK(t, snapshots.addresses(from).empty());  // still null
        int first = 5, second = 6;
        int* at = &first;
        p->SetValue(&at, sizeof at);
        RECK2_CHECK(t, snapshots.addresses(from) == std::vector<CKParameter*>{p});
        snapshots.take(from);
        at = &second;  // its block let go of the old one meanwhile
        p->SetValue(&at, sizeof at);
        RECK2_CHECK(t, !snapshots.put_back(from) && *static_cast<int**>(p->GetReadDataPtr()) == &second);
    });

    suite.run("What the host's code does to scripts after the first put_back is gone after the second",
              [](reck2::test::Suite& t) {
                  Counting s(true);
                  s.start();
                  s.run(4);
                  EngineSnapshot from, now;
                  s.snapshots.take(from);
                  const std::string straight = s.run(6);
                  CKBehavior* const counter = s.scripts[0].counter;
                  const auto open = [&] { counter->GetOutput(0)->Activate(TRUE); };
                  const auto write = [&] { s.scripts[0].text->SetValue("other", 6); };
                  const auto ask = [&] {
                      s.context->GetBehaviorManager()->AddObjectNextFrame(
                          reck2::ck::context_of(*s.context).world_object(901));
                  };
                  for (const std::function<void()>& meddle : {std::function<void()>(open), {write}, {ask}}) {
                      RECK2_CHECK(t, !s.snapshots.put_back(from));
                      meddle();
                      s.snapshots.take(now);
                      RECK2_CHECK(t, s.snapshots.compare(from, now));
                      RECK2_CHECK(t, !s.snapshots.put_back(from));
                      s.snapshots.take(now);
                      RECK2_CHECK(t, !s.snapshots.compare(from, now) && s.run(6) == straight);
                  }
              });

    // As a listener of the physics does while the world is simulated: the links fire at the graph's next start, before
    // the block itself is called again if it is on, with or without a restore in between.
    suite.run("An output opened between two frames fires in the next one, restored or not", [](reck2::test::Suite& t) {
        const auto check = [&t](bool kernels, bool on, bool restored, bool by_port) {
            Scene s(kernels);
            EngineSnapshots snapshots(*s.context);
            const auto quiet = [](const CKBehaviorContext& c) -> int {
                reck2::test::scenes.at(c.Context)->log += c.Behavior->GetName();
                c.Behavior->ActivateInput(0, FALSE);
                return CKBR_ACTIVATENEXTFRAME;
            };
            CKBehavior* const opened = s.block("k");
            CKBehavior* const other = s.block("m");
            CKBehavior* const next = s.block("b");
            CKBehavior* const never = s.block("c");
            other->SetFunction(quiet);
            opened->SetFunction(quiet);
            if (on)
                s.link(s.script->GetInput(0), opened->GetInput(0), 0);
            s.link(s.script->GetInput(0), other->GetInput(0), 0);
            s.link(opened->GetOutput(0), next->GetInput(0), 0);
            s.link(other->GetOutput(0), never->GetInput(0), 0);
            s.start();
            s.frame();
            const std::string before = s.frame();
            if (by_port)
                opened->GetOutput(0)->Activate(TRUE);
            else
                opened->ActivateOutput(0);
            if (restored) {
                EngineSnapshot now;
                snapshots.take(now);
                RECK2_CHECK(t, s.frame() == "b" + before);  // Consume the output before restoring it.
                RECK2_CHECK(t, !snapshots.put_back(now));
            }
            const std::string first = s.frame();
            RECK2_CHECK(t, first == "b" + before && s.frame() == before);
        };
        for (const bool kernels : {false, true})
            for (const bool on : {false, true})
                for (const bool restored : {false, true})
                    check(kernels, on, restored, false);
        check(true, true, false, true);
    });

    return suite.finish();
}
