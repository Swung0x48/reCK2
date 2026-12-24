// Frames of the behavior manager over objects made here, whose scripts are one function each (docs/spec/load-dump.md,
// section 7): what a frame does in which order, and when what somebody asks for takes effect.

#include <functional>
#include <map>

#include "dump.hpp"

namespace ck_load {
namespace {

using What = std::function<void()>;

// What the scripts share; each has it as its application data.
struct Frames {
    std::ostream& out;
    int frame = 0;
    std::map<std::pair<int, std::string>, What> during;  // what a script does in a frame
    CKAnimation* animation = nullptr;
};

int script(const CKBehaviorContext& c) {
    const Frames& frames = *static_cast<Frames*>(c.Behavior->GetAppData());
    const std::string name = c.Behavior->GetName();
    frames.out << "  " << name << ": delta " << c.DeltaTime << ", in the current scene "
                  << (c.CurrentScene && c.CurrentScene == c.Context->GetCurrentScene()) << ", current "
                  << (c.Context->GetBehaviorManager()->m_CurrentBehavior == c.Behavior) << ", deletion waits "
                  << c.Context->m_DeferDestroyObjects << ", animation at " << frames.animation->GetFrame() << '\n';
    if (const auto what = frames.during.find({frames.frame, name}); what != frames.during.end()) what->second();
    return name == "once" ? CKBR_OK : CKBR_ACTIVATENEXTFRAME;
}

char* writable(const char* s) { return const_cast<char*>(s); }

}  // namespace

void run_frames(CKContext& k, std::ostream& out) {
    const std::shared_ptr<void> runner = run_functions(k);
    Frames frames{out};
    CKBehaviorManager& manager = *k.GetBehaviorManager();
    auto* level = static_cast<CKLevel*>(k.CreateObject(CKCID_LEVEL, writable("level")));
    CKScene& scene = *static_cast<CKScene*>(k.CreateObject(CKCID_SCENE, writable("scene")));
    k.SetCurrentLevel(level);
    level->AddScene(&scene);
    level->LaunchScene(&scene);
    const auto object = [&](CK_CLASSID cid, const char* name, int priority) {
        auto* o = static_cast<CKBeObject*>(k.CreateObject(cid, writable(name)));
        o->SetPriority(priority);
        scene.AddObject(o);
        return o;
    };
    std::vector<CK_ID> scripts;  // a deleted one answers null
    const auto made = [&](const char* name) {
        auto* b = static_cast<CKBehavior*>(k.CreateObject(CKCID_BEHAVIOR, writable(name)));
        b->SetType(CKBEHAVIORTYPE_SCRIPT);
        b->UseFunction();
        b->SetFunction(script);
        b->SetAppData(&frames);
        scripts.push_back(b->GetID());
        return b;
    };
    const auto of = [&](CKBeObject* o, const char* name) {
        CKBehavior* b = made(name);
        o->AddScript(b);
        return b;
    };

    CKBeObject* low = object(CKCID_GROUP, "low", 0);
    CKBeObject* high = object(CKCID_GROUP, "high", 5);
    CKBeObject* late = object(CKCID_GROUP, "late", 0);
    CKBeObject* once = object(CKCID_GROUP, "once", 0);
    auto* character = static_cast<CKCharacter*>(object(CKCID_CHARACTER, "character", 3));
    CKBehavior *low1 = of(low, "low 1"), *low2 = of(low, "low 2"), *high1 = of(high, "high 1");
    CKBehavior *late1 = of(late, "late 1"), *once1 = of(once, "once"), *actor = of(character, "actor");
    CKBehavior* comes = made("comes");

    auto* walk = static_cast<CKKeyedAnimation*>(k.CreateObject(CKCID_KEYEDANIMATION, writable("walk")));
    walk->SetLength(100.0f);
    character->AddAnimation(walk);
    character->SetActiveAnimation(walk);
    character->SetAutomaticProcess(TRUE);
    frames.animation = walk;

    // Before a frame, by the host.
    const std::map<int, What> before = {
        {1, [&] {
            for (CKBeObject* o : {low, high, once, static_cast<CKBeObject*>(character)}) scene.Activate(o, FALSE);
            for (CKBehavior* b : {low1, low2, high1, once1, actor}) scene.Activate(b, TRUE);
        }},
        {6, [&] {  // both, one after the other: the last one counts, and the table adds
            scene.Activate(once1, TRUE);
            scene.DeActivate(low1);
            scene.DeActivate(late);
            scene.Activate(late, FALSE);
        }},
        {8, [&] { scene.DeActivate(actor); scene.Activate(low1, FALSE); scene.DeActivate(low1); }},
    };
    frames.during = {
        {{2, "high 1"}, [&] { scene.Activate(late, FALSE); scene.Activate(late1, FALSE); scene.DeActivate(low2); }},
        {{2, "low 1"}, [&] { low->AddScript(comes); comes->Activate(TRUE, FALSE); }},
        {{3, "high 1"}, [&] { low1->Activate(FALSE, FALSE); comes->Activate(FALSE, TRUE); }},
        {{4, "high 1"}, [&] { late->SetPriority(9); }},  // sorts the list that the frame walks
        {{5, "late 1"}, [&] { low1->Activate(TRUE, FALSE); manager.AddObjectNextFrame(low); }},
        {{7, "late 1"}, [&] { k.DestroyObject(high); }},  // still ahead: its script runs once more
        {{7, "actor"}, [&] { k.DestroyObject(late); }},   // has run
    };

    for (frames.frame = 1; frames.frame <= 10; ++frames.frame) {
        if (const auto asked = before.find(frames.frame); asked != before.end()) asked->second();
        out << "@frame " << frames.frame << "\n  next:";
        for (BeObjectTableIt it = manager.m_BeObjectNextFrame.Begin(); it != manager.m_BeObjectNextFrame.End(); ++it)
            out << ' ' << text(k.GetObject(it.GetKey())->GetName()) << ' ' << *it;
        out << '\n';
        manager.PreProcess();
        manager.Execute(20.0f);
        k.m_ObjectManager->PostProcess();  // carries out the deletions put off, as after every frame
        out << "  objects:";
        for (int i = 0; i < manager.GetObjectsCount(); ++i) out << ' ' << text(manager.GetObject(i)->GetName());
        out << "\n  scripts:";
        for (const CK_ID id : scripts)
            if (auto* const b = static_cast<CKBehavior*>(k.GetObject(id)))
                out << ' ' << text(b->GetName()) << ' ' << std::hex
                    << (b->GetFlags() & (CKBEHAVIOR_ACTIVE | CKBEHAVIOR_ACTIVATENEXTFRAME |
                                         CKBEHAVIOR_DEACTIVATENEXTFRAME | CKBEHAVIOR_RESETNEXTFRAME)) << std::dec;
        out << "\n  after: current " << (manager.m_CurrentBehavior != nullptr) << ", deletion waits "
            << k.m_DeferDestroyObjects << '\n';
    }
    manager.PreProcess();  // the other implementation marks what ran until here
    for (const CK_ID id : scripts)
        if (auto* const b = static_cast<CKBehavior*>(k.GetObject(id))) b->SetAppData(nullptr);
}

}  // namespace ck_load
