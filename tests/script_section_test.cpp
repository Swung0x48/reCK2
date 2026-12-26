// The scripts' section of an engine snapshot (own/script_section.hpp): what one context wrote, another one with the same
// scripts goes on from.

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "../src/classes/access.hpp"
#include "CKAll.h"
#include "counting_scene.hpp"
#include "reck2/ck/context.hpp"
#include "reck2/own/script_section.hpp"
#include "test.hpp"

using reck2::own::ScriptSection;
using reck2::test::Counting;

namespace {

std::vector<CKBYTE> write(CKContext& context, const char* needs = "none") {
    ScriptSection owner(context, needs);
    const CKSnapshotSection s = owner.section();
    XArray<CKBYTE> bytes;
    s.capture(s.state, bytes);
    return {bytes.Begin(), bytes.End()};
}

// Why not; empty: done.
std::string read(CKContext& context, const std::vector<CKBYTE>& bytes) {
    ScriptSection owner(context, "none");
    const CKSnapshotSection s = owner.section();
    const int size = static_cast<int>(bytes.size());
    const bool done = s.check(s.state, bytes.data(), size) && s.restore(s.state, bytes.data(), size);
    return done ? "" : owner.refused();
}

std::uint64_t hash(const std::vector<CKBYTE>& bytes) {
    std::uint64_t h = 0xcbf29ce484222325;
    for (const CKBYTE b : bytes)
        h = (h ^ b) * 0x100000001b3;
    return h;
}

}  // namespace

int main() {
    reck2::test::Suite suite;

    suite.run("Another context goes on as the first one does, from any frame, with kernels and without", [](reck2::test::Suite& t) {
        for (const bool kernels : {false, true})
            for (int frames = 0; frames < 17; ++frames) {
                Counting a(kernels);
                a.start();
                a.run(frames);
                const std::vector<CKBYTE> bytes = write(*a.context);
                Counting b(!kernels, 40);  // its objects have other numbers
                b.run(1);
                RECK2_CHECK(t, read(*b.context, bytes).empty());
                RECK2_CHECK(t, write(*b.context) == bytes);
                RECK2_CHECK(t, b.run(20) == a.run(20));
                RECK2_CHECK(t, write(*b.context) == write(*a.context));
            }
    });

    // The number is what MSVC on Windows and GCC on Linux both write; it changes with the format or the scripts above.
    suite.run("The bytes are the same whatever machine writes them", [](reck2::test::Suite& t) {
        Counting a(true);
        a.start();
        a.run(5);
        RECK2_CHECK(t, hash(write(*a.context)) == 0xa85f903629ef619c);
    });

    suite.run("An object a value names is found by its name", [](reck2::test::Suite& t) {
        const auto naming = [](Counting& s) {
            auto* const p = static_cast<CKParameterLocal*>(s.context->CreateObject(CKCID_PARAMETERLOCAL));
            p->SetGUID(CKPGUID_BEHAVIOR);
            s.script->AddLocalParameter(p);
            return p;
        };
        Counting a(true);
        Counting b(true, 40);
        CK_ID id = a.scripts[1].counter->GetID();
        naming(a)->SetValue(&id);
        CKParameterLocal* const there = naming(b);
        RECK2_CHECK(t, read(*b.context, write(*a.context)).empty());
        RECK2_CHECK(t, there->GetValueObject() == b.scripts[1].counter);
    });

    suite.run("The active objects and the next frame's table come back in their order", [](reck2::test::Suite& t) {
        reck2::test::Scene a, b, other;
        const auto object = [](reck2::test::Scene& s, CK_ID id) { return reck2::ck::context_of(*s.context).world_object(id); };
        const auto table = [](reck2::test::Scene& s) {
            std::vector<std::pair<CK_ID, int>> list;
            const BeObjectTable& next = s.context->GetBehaviorManager()->m_BeObjectNextFrame;
            for (auto i = next.Begin(); i != next.End(); ++i)
                list.emplace_back(i.GetKey(), *i);
            return list;
        };
        CKBehaviorManager& manager = *a.context->GetBehaviorManager();
        // The last bucket of 8 three times, so two go on at the front; one request that cancels out.
        for (const CK_ID id : {903u, 911u, 919u, 904u})
            object(b, id);
        manager.AddObject(object(a, 904));
        manager.AddObject(object(a, 903));
        for (const CK_ID id : {919u, 911u, 903u})
            manager.AddObjectNextFrame(object(a, id));
        manager.RemoveObjectNextFrame(object(a, 911));
        const std::vector<CKBYTE> bytes = write(*a.context);
        RECK2_CHECK(t, table(a).front().first != 919 && table(a).back().first == 919);
        RECK2_CHECK(t, read(*b.context, bytes).empty() && table(b) == table(a));
        const CKBehaviorManager& restored = *b.context->GetBehaviorManager();
        RECK2_CHECK(t, restored.m_BeObjects.Size() == 2 && restored.m_BeObjects[0]->GetID() == manager.m_BeObjects[0]->GetID());
        // Requests to come fall into the same places.
        for (reck2::test::Scene* const s : {&a, &b})
            s->context->GetBehaviorManager()->AddObjectNextFrame(object(*s, 904));
        RECK2_CHECK(t, table(b) == table(a) && write(*a.context) == write(*b.context));
        RECK2_CHECK(t, read(*other.context, bytes).find("nothing here is called") != std::string::npos);
    });

    suite.run("Bytes for other needs, other scripts or without their address are refused, and nothing is written",
              [](reck2::test::Suite& t) {
                  Counting a(true);
                  a.start();
                  a.run(3);
                  Counting b(true);
                  const std::vector<CKBYTE> before = write(*b.context);
                  RECK2_CHECK(t, read(*b.context, write(*a.context, "sound")).find("sound") != std::string::npos);
                  std::vector<CKBYTE> longer = write(*a.context);
                  longer.resize(longer.size() + 4);
                  RECK2_CHECK(t, !read(*b.context, longer).empty() && write(*b.context) == before);

                  auto* const p = static_cast<CKParameterLocal*>(a.context->CreateObject(CKCID_PARAMETERLOCAL));
                  a.scripts[0].script->AddLocalParameter(p);
                  RECK2_CHECK(t, read(*b.context, write(*a.context)).find("(Script) has another structure") != std::string::npos);
                  auto* const q = static_cast<CKParameterLocal*>(b.context->CreateObject(CKCID_PARAMETERLOCAL));
                  b.scripts[0].script->AddLocalParameter(q);
                  p->SetGUID(CKPGUID_POINTER);
                  q->SetGUID(CKPGUID_POINTER);
                  RECK2_CHECK(t, read(*b.context, write(*a.context)).empty());
                  int something = 5;
                  int* at = &something;
                  p->SetValue(&at, sizeof at);
                  RECK2_CHECK(t, read(*b.context, write(*a.context)).find("which nobody has made here") != std::string::npos);
              });

    return suite.finish();
}
