#pragma once

// What the tests of snapshots run.

#include <string>
#include <vector>

#include "reck2/own/engine_snapshot.hpp"
#include "script_scene.hpp"

namespace reck2::test {

inline const CKGUID CounterBlock(0x998f000f, 0xf000f899);

// Two scripts that count to 4, a step every third frame, then a block that stays on for a second frame. Each call of a
// block makes a text longer.
struct Counting : Scene {
    struct Script {
        CKBehavior* script;
        CKBehavior* counter;
        CKParameterLocal* text;
    };
    std::vector<Script> scripts;
    own::EngineSnapshots snapshots{*context};

    explicit Counting(bool kernels, int first_object = 1) : Scene(kernels, first_object) {
        CKBehavior* const first = script;
        scripts.push_back(count());
        script = make("Second");
        script->UseGraph();
        script->SetType(CKBEHAVIORTYPE_SCRIPT);
        script->CreateInput(const_cast<char*>("In"));
        scripts.push_back(count());
        script = first;
        count_along();
    }
    // An empty context, for the scripts of another one; know() finds them.
    Counting(Empty empty, bool kernels) : Scene(empty, kernels) { count_along(); }
    // The scripts are those of `other`, with its numbers.
    void know(const Counting& other) {
        const auto here = [this]<typename T>(T* o) { return static_cast<T*>(context->GetObject(o->GetID())); };
        for (const Script& s : other.scripts)
            scripts.push_back({here(s.script), here(s.counter), here(s.text)});
        script = scripts[0].script;
    }
    void count_along() {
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

}  // namespace reck2::test
