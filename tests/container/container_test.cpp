// CKRuntimeSnapshot on reCK2's script classes: the scripts' state goes through its Capture and Restore, and the scripts
// themselves are made by its CreateObjects from bytes, in a context that has nothing.

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "../counting_scene.hpp"
#include "../test.hpp"
#include "CKAll.h"
#include "CKRuntimeSnapshot.h"
#include "reck2/own/address_values.hpp"
#include "reck2/own/script_objects.hpp"
#include "reck2/own/script_section.hpp"

using reck2::own::AddressValues;
using reck2::own::Engine;
using reck2::own::ScriptObjects;
using reck2::own::ScriptSection;
using reck2::test::Counting;
using reck2::test::Empty;

CKObjectDeclaration* FillBehaviorCounterDecl();

namespace {

constexpr CKDWORD Revision = 7;
using Bytes = std::vector<CKBYTE>;

Bytes bytes_of(const XArray<CKBYTE>& a) {
    return {a.Begin(), a.End()};
}
int size(const Bytes& b) {
    return static_cast<int>(b.size());
}

// A callback that writes down what it is told.
CKERROR note(const CKBehaviorContext& c) {
    const auto scene = reck2::test::scenes.find(c.Context);
    if (scene != reck2::test::scenes.end())  // not while its context goes
        scene->second->log += "<" + std::to_string(c.CallbackMessage) + ">";
    return CK_OK;
}
const std::string Resumed = "<" + std::to_string(CKM_BEHAVIORRESUME) + ">";

// The functions the blocks of the tests are given beside their prototypes'.
struct Names : reck2::own::FunctionNames {
    std::map<std::string, Engine::Function> known{{"note", reinterpret_cast<Engine::Function>(&note)},
                                                  {"pass on", reinterpret_cast<Engine::Function>(&reck2::test::pass_on)}};

    reck2::program::Name name(Engine::Function f) override {
        for (const auto& [name, function] : known)
            if (function == f)
                return name;
        return std::nullopt;
    }
    Engine::Function function(const std::string& name) override {
        const auto found = known.find(name);
        return found == known.end() ? nullptr : found->second;
    }
};

Bytes capture(CKContext& context) {
    ScriptSection scripts(context, "none");
    const CKSnapshotSection section = scripts.section();
    XArray<CKBYTE> out;
    return CKRuntimeSnapshot::Capture(&context, Revision, out, &section, 1) == CK_SNAPSHOT_OK ? bytes_of(out) : Bytes{};
}

CKSnapshotResult restore(CKContext& context, const Bytes& state) {
    ScriptSection scripts(context, "none");
    const CKSnapshotSection section = scripts.section();
    const CKSnapshotResult result =
        CKRuntimeSnapshot::Restore(&context, Revision, state.data(), size(state), &section, 1);
    if (result != CK_SNAPSHOT_OK && !scripts.refused().empty())
        std::printf("    %s\n", scripts.refused().c_str());
    return result;
}

// The part of that which is the scripts'.
Bytes section(CKContext& context) {
    ScriptSection scripts(context, "none");
    const CKSnapshotSection s = scripts.section();
    XArray<CKBYTE> out;
    s.capture(s.state, out);
    return bytes_of(out);
}

// Everything an empty context needs.
struct Snapshot {
    Bytes table, structure, state;
    bool operator==(const Snapshot&) const = default;
};

Snapshot full(CKContext& context) {
    Names names;
    XArray<CKBYTE> table;
    CKRuntimeSnapshot::CaptureObjects(&context, Revision, table);
    return {bytes_of(table), ScriptObjects(context, names).write(), capture(context)};
}

// The objects and the scripts' structure. Why not; empty: done.
std::string make(CKContext& context, const Snapshot& from) {
    Names names;
    ScriptObjects scripts(context, names);
    if (!scripts.read(from.structure))
        return scripts.refused();
    const CKSnapshotObjectMaker maker = scripts.maker();
    const CKSnapshotResult made =
        CKRuntimeSnapshot::CreateObjects(&context, Revision, from.table.data(), size(from.table), &maker);
    if (made != CK_SNAPSHOT_OK)
        return "CreateObjects says " + std::to_string(made);
    return scripts.complete() ? "" : scripts.refused();
}

std::uint64_t hash(const Bytes& bytes) {
    std::uint64_t h = 0xcbf29ce484222325;
    for (const CKBYTE b : bytes)
        h = (h ^ b) * 0x100000001b3;
    return h;
}

void sum(CKContext*, CKParameterOut* result, CKParameterIn* a, CKParameterIn* b) {
    int x = 0, y = 0;
    a->GetValue(&x);
    b->GetValue(&y);
    x = x * 10 + y;
    result->SetValue(&x);
}

// For an integer and a float; an operation with the two the other way round finds it swapped.
const CKGUID SumOperation(0x5e1f0001, 0x5e1f0002);
void register_sum(CKContext& context) {
    CKParameterManager& types = *context.GetParameterManager();
    types.RegisterOperationType(SumOperation, const_cast<char*>("Test Sum"));
    CKGUID out = CKPGUID_INT, a = CKPGUID_INT, b = CKPGUID_FLOAT, operation = SumOperation;
    types.RegisterOperationFunction(operation, out, a, b, sum);
}

// A manager as the physics' one: a Play makes its surroundings only when it is a start and not the end of a pause.
struct Surroundings : CKBaseManager {
    bool there = false;

    explicit Surroundings(CKContext& context)
        : CKBaseManager(&context, CKGUID(0x5e1f0005, 0x5e1f0006), const_cast<char*>("Surroundings")) {
        context.RegisterNewManager(this);
    }
    CKERROR OnCKPlay() override {
        there = there || m_Context->IsReseted();
        return CK_OK;
    }
    CKERROR OnCKPostReset() override {
        there = false;
        return CK_OK;
    }
    CKDWORD GetValidFunctionsMask() override { return CKMANAGER_FUNC_OnCKPlay | CKMANAGER_FUNC_OnCKPostReset; }
};

// The scripts under an object in the scene of a level, played by the context itself.
struct Level : Counting {
    CKLevel* level = nullptr;
    CKBeObject* owner = nullptr;
    CKParameterOperation* operation = nullptr;
    CKBeObject* passing = nullptr;  // came while the level ran
    Surroundings* surroundings = new Surroundings(*context);  // the context's

    explicit Level(bool kernels) : Counting(kernels) {
        register_sum(*context);
        context->SetRandomSeed(984);
        level = static_cast<CKLevel*>(context->CreateObject(CKCID_LEVEL, const_cast<char*>("Level")));
        owner = static_cast<CKBeObject*>(context->CreateObject(CKCID_BEOBJECT, const_cast<char*>("Owner")));
        CKBehavior* const graph = scripts[1].script;
        operation =
            static_cast<CKParameterOperation*>(context->CreateObject(CKCID_PARAMETEROPERATION, const_cast<char*>("Sum")));
        operation->Reconstruct(const_cast<char*>("Sum"), SumOperation, CKPGUID_INT, CKPGUID_FLOAT, CKPGUID_INT);
        graph->AddParameterOperation(operation);
        scripts[0].counter->SetCallbackFunction(note);
        contents();
        context->Reset();
        // What a reset takes away: an object, and parameters in a script.
        passing = static_cast<CKBeObject*>(
            context->CreateObject(CKCID_BEOBJECT, const_cast<char*>("Passing"), CK_OBJECTCREATION_DYNAMIC));
        for (const int value : {3, 4}) {
            auto* const p = static_cast<CKParameterLocal*>(
                context->CreateObject(CKCID_PARAMETERLOCAL, nullptr, CK_OBJECTCREATION_DYNAMIC));
            p->SetGUID(value == 3 ? CKPGUID_FLOAT : CKPGUID_INT);
            p->SetValue(&value, sizeof value);
            graph->AddLocalParameter(p);
            (value == 3 ? operation->GetInParameter1() : operation->GetInParameter2())->SetDirectSource(p);
        }
    }
    Level(Empty empty, bool kernels) : Counting(empty, kernels) { register_sum(*context); }
    // Before there is anything: a level that is gone again starts and is paused, for the managers.
    void start_managers() {
        CKObject* const passing = context->CreateObject(CKCID_LEVEL);
        context->SetCurrentLevel(static_cast<CKLevel*>(passing));
        context->Play();
        context->Pause();
        context->SetCurrentLevel(nullptr);
        context->DestroyObject(passing);
    }
    // What the world's objects contain: not in the bytes yet, so each side does it by hand.
    void contents() {
        context->SetCurrentLevel(level);
        level->GetLevelScene()->AddObjectToScene(owner);
        for (const Script& s : scripts)
            owner->AddScript(s.script);
    }
    void know(const Level& other) {
        Counting::know(other);
        level = static_cast<CKLevel*>(context->GetObject(other.level->GetID()));
        owner = static_cast<CKBeObject*>(context->GetObject(other.owner->GetID()));
        operation = static_cast<CKParameterOperation*>(context->GetObject(other.operation->GetID()));
    }
    int calculate() {
        int result = 0;
        operation->DoOperation();
        operation->GetOutParameter()->GetValue(&result);
        return result;
    }
    // Who runs in the next frames, and what the texts have come to.
    std::string process(int frames) {
        std::string all;
        for (int i = 0; i < frames; ++i) {
            log.clear();
            runner->prepare();
            context->Process();
            all += log + "," + std::to_string(text(scripts[0]).size()) + " ";
        }
        return all;
    }
};

int register_blocks() {
    static CKPluginInfo info;
    info.m_GUID = CKGUID(0x5e1f0003, 0x5e1f0004);
    info.m_Type = CKPLUGIN_BEHAVIOR_DLL;
    return CKGetPluginManager()->RegisterStaticPlugin(
        const_cast<char*>("counter"), [] { return 1; }, [](int) { return &info; }, nullptr,
        [](XObjectDeclarationArray* all) { CKStoreDeclaration(all, FillBehaviorCounterDecl()); });
}

}  // namespace

int main() {
    CKStartUp();
    if (register_blocks() != CK_OK)
        return 1;
    reck2::test::Suite suite;

    suite.run("Capture and Restore take the scripts' state as a section, from any frame, with kernels and without",
              [](reck2::test::Suite& t) {
                  for (const bool kernels : {false, true})
                      for (int frames = 0; frames < 17; ++frames) {
                          Counting a(kernels);
                          a.start();
                          a.run(frames);
                          const Bytes state = capture(*a.context);
                          RECK2_CHECK(t, !state.empty());
                          Counting b(!kernels, 40);  // its objects have other numbers
                          b.run(1);
                          RECK2_CHECK(t, restore(*b.context, state) == CK_SNAPSHOT_OK);
                          RECK2_CHECK(t, capture(*b.context) == state);
                          RECK2_CHECK(t, b.run(20) == a.run(20));
                          RECK2_CHECK(t, capture(*b.context) == capture(*a.context));
                      }
              });

    suite.run("Without the section there is no snapshot", [](reck2::test::Suite& t) {
        Counting a(true);
        XArray<CKBYTE> out;
        RECK2_CHECK(t, CKRuntimeSnapshot::Capture(a.context.get(), Revision, out) == CK_SNAPSHOT_UNSUPPORTED);
        const Bytes state = capture(*a.context);
        RECK2_CHECK(t, CKRuntimeSnapshot::Restore(a.context.get(), Revision, state.data(), size(state)) != CK_SNAPSHOT_OK);
    });

    suite.run("An empty context becomes the same scripts and goes on as they do", [](reck2::test::Suite& t) {
        for (const bool kernels : {false, true})
            for (int frames = 0; frames < 17; ++frames) {
                Counting a(kernels, frames + 1);
                a.start();
                a.run(frames);
                const Snapshot from = full(*a.context);
                Counting b(Empty{}, !kernels);
                RECK2_CHECK(t, make(*b.context, from) == "");
                RECK2_CHECK(t, restore(*b.context, from.state) == CK_SNAPSHOT_OK);
                RECK2_CHECK(t, full(*b.context) == from);
                b.know(a);
                RECK2_CHECK(t, b.run(20) == a.run(20));
                RECK2_CHECK(t, full(*b.context) == full(*a.context));
                // Its callback is there too: this one installs the block's function.
                CKBehavior* const counter = b.scripts[1].counter;
                const CKBEHAVIORFCT function = counter->GetFunction();
                counter->SetFunction(reck2::test::pass_on);
                counter->CallCallbackFunction(CKM_BEHAVIORLOAD);
                RECK2_CHECK(t, function && counter->GetFunction() == function);
            }
    });

    // docs/spec/full-snapshot.md, "The order".
    suite.run("In a level: the objects, their contents, Restore, Play", [](reck2::test::Suite& t) {
        for (const int frames : {1, 4, 5, 12}) {
            Level a(true);
            RECK2_CHECK(t, a.context->Play() == CK_OK);
            for (const Counting::Script& s : a.scripts)
                s.script->ActivateInput(0);
            RECK2_CHECK(t, a.process(frames).starts_with("s1s1,40 "));
            const Snapshot from = full(*a.context);
            RECK2_CHECK(t, a.surroundings->there);
            const auto made = [&](Level& b) {
                RECK2_CHECK(t, make(*b.context, from) == "");
                b.know(a);
            };

            Level b(Empty{}, false);
            made(b);
            RECK2_CHECK(t, restore(*b.context, from.state) == CK_SNAPSHOT_TOPOLOGY);  // the owner has no scripts yet
            b.contents();
            RECK2_CHECK(t, restore(*b.context, from.state) == CK_SNAPSHOT_OK);
            RECK2_CHECK(t, full(*b.context) == from);
            // It goes on, nothing starts again: the blocks are told so, and nobody else changed anything.
            b.log.clear();
            RECK2_CHECK(t, b.context->Play() == CK_OK && full(*b.context) == from);
            RECK2_CHECK(t, b.log == Resumed);

            // That Play is no start, so a manager that waits for one has nothing; it gets one before the objects are made.
            RECK2_CHECK(t, !b.surroundings->there);
            Level started(Empty{}, true);
            started.start_managers();
            RECK2_CHECK(t, started.surroundings->there);
            made(started);
            started.contents();
            RECK2_CHECK(t, restore(*started.context, from.state) == CK_SNAPSHOT_OK);
            RECK2_CHECK(t, started.context->Play() == CK_OK && full(*started.context) == from);
            RECK2_CHECK(t, started.surroundings->there);

            // The first Play is a reset, and the objects that came while the level ran go.
            Level early(Empty{}, false);
            made(early);
            early.contents();
            RECK2_CHECK(t, early.context->Play() == CK_OK);
            RECK2_CHECK(t, restore(*early.context, from.state) == CK_SNAPSHOT_BUSY);
            RECK2_CHECK(t, !early.context->GetObject(a.passing->GetID()));
            early.context->Pause();
            RECK2_CHECK(t, restore(*early.context, from.state) == CK_SNAPSHOT_TOPOLOGY);

            const std::string on = a.process(20);
            RECK2_CHECK(t, on.find("e5e5") != std::string::npos && b.process(20) == on && started.process(20) == on);
            RECK2_CHECK(t, a.calculate() == 43 && b.calculate() == 43);
            const Snapshot x = full(*a.context), y = full(*b.context);
            RECK2_CHECK(t, x.table == y.table && x.structure == y.structure);
            RECK2_CHECK(t, section(*a.context) == section(*b.context));  // the clocks ran on by themselves
        }
    });

    suite.run("What the values point to comes from bytes, before the state is checked", [](reck2::test::Suite& t) {
        const auto parameter = [](Counting& in, CKBehavior* graph, CKGUID type) {
            auto* const p = static_cast<CKParameterLocal*>(in.context->CreateObject(CKCID_PARAMETERLOCAL));
            p->SetGUID(type);
            graph->AddLocalParameter(p);
            return p->GetID();
        };
        Counting a(true);
        CKBehavior* const graph = a.scripts[0].script;
        const CK_ID list = parameter(a, graph, CKPGUID_OBJECTARRAY), option = parameter(a, graph, CKPGUID_COPYDEPENDENCIES);
        const CK_ID unset = parameter(a, graph, CKPGUID_POINTER);
        const auto collection = [](CKContext& c, CK_ID p) {
            return *static_cast<XObjectArray**>(static_cast<CKParameter*>(c.GetObject(p))->GetWriteDataPtr());
        };
        const auto dependencies = [](CKContext& c, CK_ID p) {
            return *static_cast<CKDependencies**>(static_cast<CKParameter*>(c.GetObject(p))->GetWriteDataPtr());
        };
        collection(*a.context, list)->PushBack(graph->GetID());
        collection(*a.context, list)->PushBack(list);
        dependencies(*a.context, option)->Resize(3);
        dependencies(*a.context, option)->m_Flags = CK_DEPENDENCIES_CUSTOM;
        (*dependencies(*a.context, option))[2] = 21;
        const Snapshot from = full(*a.context);
        AddressValues addresses(*a.context);
        const Bytes values = addresses.write();
        RECK2_CHECK(t, addresses.refused().empty() && !from.state.empty());

        Counting b(Empty{}, true);
        RECK2_CHECK(t, make(*b.context, from) == "");
        AddressValues into(*b.context);
        const auto with = [&](const Bytes& some) {
            ScriptSection scripts(*b.context, "none", {},
                                  [&]() -> std::string { return into.read(some) ? "" : into.refused(); });
            const CKSnapshotSection section = scripts.section();
            return CKRuntimeSnapshot::Restore(b.context.get(), Revision, from.state.data(), size(from.state), &section, 1);
        };
        RECK2_CHECK(t, with(Bytes(values.begin(), values.end() - 4)) != CK_SNAPSHOT_OK && !into.refused().empty());
        RECK2_CHECK(t, with(values) == CK_SNAPSHOT_OK);
        RECK2_CHECK(t, collection(*b.context, list)->Size() == 2 && (*collection(*b.context, list))[1] == list);
        RECK2_CHECK(t, dependencies(*b.context, option)->m_Flags == CK_DEPENDENCIES_CUSTOM);
        RECK2_CHECK(t, dependencies(*b.context, option)->Size() == 3 && (*dependencies(*b.context, option))[2] == 21);
        RECK2_CHECK(t, full(*b.context) == from && into.write() == values);

        // An address that nobody can write is a refusal with the name of the value.
        const void* const somewhere = &values;
        static_cast<CKParameter*>(a.context->GetObject(unset))->SetValue(&somewhere, sizeof somewhere);
        RECK2_CHECK(t, addresses.write().empty() && addresses.refused().find("(Pointer)") != std::string::npos);
    });

    // What MSVC on Windows and GCC on Linux both write; it changes with a format or the scripts above.
    suite.run("The bytes are the same whatever machine writes them", [](reck2::test::Suite& t) {
        Level a(true);
        a.start();
        a.run(5);  // the clock stands still
        const Snapshot from = full(*a.context);
        RECK2_CHECK(t, hash(from.table) == 0x2ba2283f9919f2ff);
        RECK2_CHECK(t, hash(from.structure) == 0xd1d417907d416ea8);
        RECK2_CHECK(t, hash(from.state) == 0x621aad714678e0cd);
    });

    suite.run("Bytes that do not fit are refused, and nothing has changed", [](reck2::test::Suite& t) {
        Counting a(true);
        const Snapshot from = full(*a.context);
        Counting b(Empty{}, true);
        Names names;
        ScriptObjects scripts(*b.context, names);
        for (std::size_t n = 0; n < from.structure.size(); n += 4)
            RECK2_CHECK(t, !scripts.read(std::span(from.structure).first(n)));
        names.known.erase("pass on");
        RECK2_CHECK(t, !scripts.read(from.structure) && scripts.refused().find("'pass on'") != std::string::npos);
        RECK2_CHECK(t, make(*b.context, from) == "");
        RECK2_CHECK(t, make(*b.context, from) == "the context has scripts already");
        // A table with more scripts than the structure.
        Counting c(Empty{}, true);
        Snapshot mixed = from;
        a.make("New");
        mixed.table = full(*a.context).table;
        RECK2_CHECK(t, make(*c.context, mixed) == "the table has script objects that the program does not know");
        // A block runs a function nobody can name.
        a.scripts[0].counter->SetFunction([](const CKBehaviorContext&) { return 0; });
        RECK2_CHECK(t, full(*a.context).structure.empty());
    });

    return suite.finish();
}
