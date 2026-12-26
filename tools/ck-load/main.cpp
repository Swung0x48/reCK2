// Loads files of the game as the game does, runs none of their frames, and writes what the CK API shows after it
// (docs/spec/load-dump.md).
//
//   ck_load ROOT OUT FILE... [STEP...]
//
// ROOT: the game's folder. The first file is the composition (base.cmo), every other one is loaded into its level as
// the block Object Load does it. A file is named from ROOT or with its whole path. The steps are done in the order they
// stand, between the files: see kSteps.
//
// Only the public CK API is used, so this source runs with whichever script classes the engine is built with.

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "CKNewObjects.h"
#include "bmmo_headless_plugin_registry.h"
#include "dump.hpp"
#include "null_managers.hpp"

namespace {

namespace fs = std::filesystem;

[[noreturn]] void fail(const std::string& what) {
    std::cerr << "ck_load: " << what << std::endl;
    std::_Exit(1);  // the engine's plugins are not made for an end in the middle
}

void check(CKERROR result, const std::string& what) {
    if (result != CK_OK) fail(what + ": error " + std::to_string(result));
}

// --- The callbacks -------------------------------------------------------------------------------------------------
// Every prototype's callback is put behind one that writes the call down first. CK keeps no other way to its order, and
// a block's callback has no room for a pointer of ours, so this is the program's one piece of global state.

struct Callbacks {
    std::map<std::pair<CKDWORD, CKDWORD>, CKBEHAVIORCALLBACKFCT> originals;  // by prototype
    std::ofstream* out = nullptr;
    int calls = 0;
    // The answers of probe():
    CKDWORD mask = 0;
    void* argument = nullptr;
} g_callbacks;

// The mask bit of a message (CKCB_... of CKM_...).
CKDWORD mask_bit(CKDWORD message) {
    static constexpr CKDWORD bits[] = {
        0, CKCB_BEHAVIORPRESAVE, CKCB_BEHAVIORDELETE, CKCB_BEHAVIORATTACH, CKCB_BEHAVIORDETACH, CKCB_BEHAVIORPAUSE,
        CKCB_BEHAVIORRESUME, CKCB_BEHAVIORCREATE, 0, CKCB_BEHAVIORRESET, CKCB_BEHAVIORPOSTSAVE, CKCB_BEHAVIORLOAD,
        CKCB_BEHAVIOREDITED, CKCB_BEHAVIORSETTINGSEDITED, CKCB_BEHAVIORREADSTATE, CKCB_BEHAVIORNEWSCENE,
        CKCB_BEHAVIORACTIVATESCRIPT, CKCB_BEHAVIORDEACTIVATESCRIPT, CKCB_BEHAVIORRESETINBREAKPOINT};
    return message < std::size(bits) ? bits[message] : 0;
}

const char* message_name(CKDWORD message) {
    static constexpr const char* names[] = {"0", "PreSave", "Delete", "Attach", "Detach", "Pause", "Resume", "Create",
        "8", "Reset", "PostSave", "Load", "Edited", "SettingsEdited", "ReadState", "NewScene", "ActivateScript",
        "DeactivateScript", "ResetInBreakpoint"};
    return message < std::size(names) ? names[message] : "?";
}

CKERROR probe(const CKBehaviorContext& c) {
    g_callbacks.mask |= mask_bit(c.CallbackMessage);
    g_callbacks.argument = c.CallbackArg;
    return CK_OK;
}

CKERROR write_down(const CKBehaviorContext& c) {
    CKBehavior* b = c.Behavior;
    const CKGUID guid = b->GetPrototypeGuid();
    *g_callbacks.out << "  " << g_callbacks.calls++ << ": " << message_name(c.CallbackMessage) << " #" << b->GetID() << ' '
                     << ck_load::guid(guid) << ' ' << ck_load::text(b->GetPrototypeName()) << std::endl;  // there when it crashes
    return g_callbacks.originals.at({guid.d1, guid.d2})(c);
}

// A prototype has no question for its mask and argument, so a behavior with its data is asked: which messages it lets
// through to a callback, and with what.
void watch_callbacks(CKContext& context, const std::vector<CKBehaviorPrototype*>& prototypes) {
    auto* asked = static_cast<CKBehavior*>(context.CreateObject(CKCID_BEHAVIOR));
    for (CKBehaviorPrototype* p : prototypes) {
        const CKBEHAVIORCALLBACKFCT original = p->GetBehaviorCallbackFct();
        if (!original) continue;
        g_callbacks.mask = 0;
        g_callbacks.argument = nullptr;
        asked->InitFctPtrFromPrototype(p);
        asked->SetCallbackFunction(probe);
        for (CKDWORD message = 0; message < CKM_MAX_BEHAVIOR_CALLBACKS; ++message) asked->CallCallbackFunction(message);
        const CKGUID guid = p->GetGuid();
        g_callbacks.originals[{guid.d1, guid.d2}] = original;
        p->SetBehaviorCallbackFct(write_down, g_callbacks.mask, g_callbacks.argument);
    }
    asked->SetCallbackFunction(nullptr);
    context.DestroyObject(asked);
}

// --- The engine ----------------------------------------------------------------------------------------------------

CKERROR console(CKUICallbackStruct& data, void*) {
    const bool said = data.Reason == CKUIM_OUTTOCONSOLE || data.Reason == CKUIM_OUTTOINFOBAR ||
                      data.Reason == CKUIM_DEBUGMESSAGESEND;
    if (said && data.ConsoleString) std::cerr << "[CK] " << data.ConsoleString << '\n';
    return CK_OK;
}

CKContext& start(const fs::path& root) {
    check(CKStartUp(), "CKStartUp");
    CKPluginManager* plugins = CKGetPluginManager();
    const auto add = [&](const char* name, auto... parts) {
        const CKERROR result = plugins->RegisterStaticPlugin(const_cast<CKSTRING>(name), parts...);
        if (result != CKERR_ALREADYPRESENT) check(result, std::string("plugin ") + name);
    };
    add("NullInput", nullptr, bmmo::sim::null_input_manager_plugin_info, nullptr, nullptr);
    add("NullSound", nullptr, bmmo::sim::null_sound_manager_plugin_info, nullptr, nullptr);
    for (const auto& p : bmmo::sim::kHeadlessStaticPlugins)
        add(p.name, p.get_info_count, p.get_info, p.get_reader, p.register_declarations);
    if (!plugins->GetPluginCount(CKPLUGIN_RENDERENGINE_DLL)) fail("no render engine");

    CKContext* context = nullptr;
    check(CKCreateContext(&context, nullptr, 0, 0), "CKCreateContext");
    context->SetVirtoolsVersion(CK_VIRTOOLS_DEV, 0x2000043);
    context->SetInterfaceMode(FALSE, console, nullptr);

    const auto path = [&](int category, const fs::path& folder) {
        XString s(folder.string().c_str());
        context->GetPathManager()->AddPath(category, s);
    };
    path(DATA_PATH_IDX, root);
    path(DATA_PATH_IDX, root / "3D Entities");
    path(BITMAP_PATH_IDX, root / "Textures");
    path(BITMAP_PATH_IDX, root);
    path(SOUND_PATH_IDX, root / "Sounds");
    path(SOUND_PATH_IDX, root);

    CKRenderManager* render = context->GetRenderManager();
    CKRECT rect{0, 0, 640, 480};
    if (render->GetRenderDriverCount() > 0) render->CreateRenderContext(nullptr, 0, &rect, FALSE, 32);
    return *context;
}

// --- The files -----------------------------------------------------------------------------------------------------

using Ids = std::vector<CK_ID>;

Ids ids_of(CKContext& context, CKObjectArray& array) {
    Ids ids;
    for (array.Reset(); !array.EndOfList(); array.Next())
        if (CKObject* object = array.GetData(&context)) ids.push_back(object->GetID());
    return ids;
}

Ids load_composition(CKContext& context, const std::string& file) {
    context.Reset();
    context.ClearAll();
    CKFile* reader = context.CreateCKFile();
    check(reader->OpenFile(const_cast<CKSTRING>(file.c_str()),
                           static_cast<CK_LOAD_FLAGS>(CK_LOAD_DEFAULT | CK_LOAD_CHECKDEPENDENCIES)), "open " + file);
    CKObjectArray* objects = CreateCKObjectArray();
    check(reader->LoadFileData(objects), "load " + file);
    context.DeleteCKFile(reader);
    if (!context.GetCurrentLevel()) fail("no level in " + file);
    const Ids ids = ids_of(context, *objects);
    DeleteCKObjectArray(objects);
    return ids;
}

// As the block Object Load with all its settings at "TRUE".
Ids load_into_level(CKContext& context, const std::string& file) {
    CKObjectArray* objects = CreateCKObjectArray();
    context.SetAutomaticLoadMode(CKLOAD_OK, CKLOAD_OK, CKLOAD_USECURRENT, CKLOAD_USECURRENT);
    check(context.Load(const_cast<CKSTRING>(file.c_str()), objects,
                       static_cast<CK_LOAD_FLAGS>(CK_LOAD_DEFAULT | CK_LOAD_AUTOMATICMODE | CK_LOAD_AS_DYNAMIC_OBJECT)),
          "load " + file);
    const Ids ids = ids_of(context, *objects);
    DeleteCKObjectArray(objects);

    CKLevel* level = context.GetCurrentLevel();
    CKLevel* loaded = nullptr;
    for (CK_ID id : ids)
        if (CKIsChildClassOf(context.GetObject(id), CKCID_LEVEL)) loaded = static_cast<CKLevel*>(context.GetObject(id));
    if (loaded) {
        level->Merge(loaded, FALSE);
        return ids;
    }
    level->BeginAddSequence(TRUE);
    for (CK_ID id : ids) {
        CKObject* object = context.GetObject(id);
        if (CKIsChildClassOf(object, CKCID_SCENE)) level->AddScene(static_cast<CKScene*>(object));
        else level->AddObject(object);
    }
    level->BeginAddSequence(FALSE);
    return ids;
}

// --- The steps: what else makes, fills or deletes script objects without a frame ---------------------------------------

struct Run {
    CKContext& context;
    const std::vector<CKBehaviorPrototype*>& prototypes;
    Ids last;                // the objects of the last file
    std::string out;         // the dump's path
    std::ostringstream records;  // what a step adds to the dump
};

std::vector<CKBeObject*> owners_of_scripts(CKContext& context) {
    std::vector<CKBeObject*> owners;
    for (int i = 1; i <= context.m_ObjectManager->GetObjectsCount(); ++i) {
        CKObject* object = context.GetObject(static_cast<CK_ID>(i));
        if (object && CKIsChildClassOf(object, CKCID_BEOBJECT) && static_cast<CKBeObject*>(object)->GetScriptCount())
            owners.push_back(static_cast<CKBeObject*>(object));
    }
    return owners;
}

// Every start value back into its object, as a scene's reset does it: Load without a file.
void reset(Run& run) {
    CKLevel* level = run.context.GetCurrentLevel();
    std::vector<CKScene*> scenes{level->GetLevelScene()};
    for (int i = 0; i < level->GetSceneCount(); ++i) scenes.push_back(level->GetScene(i));
    for (CKScene* scene : scenes) {
        for (CKSceneObjectIterator it = scene->GetObjectIterator(); !it.End(); it++) {
            CKObject* object = run.context.GetObject(it.GetObjectID());
            CKStateChunk* start_value = it.GetObjectDesc()->m_InitialValue;
            if (object && start_value) CKReadObjectState(object, start_value);
        }
    }
}

// A copy of every object with scripts, as the block Object Copy makes one; not of the level and its scenes.
void copy(Run& run) {
    for (CKBeObject* owner : owners_of_scripts(run.context))
        if (!CKIsChildClassOf(owner, CKCID_SCENE) && !CKIsChildClassOf(owner, CKCID_LEVEL)) run.context.CopyObject(owner);
}

void unload(Run& run) {
    run.context.DestroyObjects(run.last.data(), static_cast<int>(run.last.size()));
    run.last.clear();
}

// What stays when the other end goes: a port that is in no list of its behavior, links that are in no graph. Then which
// classes are told of whose deletion, as each class registered it.
void cut(Run& run) {
    const auto create = [&](CK_CLASSID cid, const char* name) {
        return run.context.CreateObject(cid, const_cast<CKSTRING>(name));
    };
    auto* behavior = static_cast<CKBehavior*>(create(CKCID_BEHAVIOR, "goes"));
    behavior->CreateOutput(const_cast<CKSTRING>("without its owner"));
    behavior->RemoveOutput(0);
    run.context.DestroyObject(behavior);
    for (const bool start_goes : {true, false}) {
        auto* start = static_cast<CKBehaviorIO*>(create(CKCID_BEHAVIORIO, "start"));
        auto* end = static_cast<CKBehaviorIO*>(create(CKCID_BEHAVIORIO, "end"));
        auto* link = static_cast<CKBehaviorLink*>(create(CKCID_BEHAVIORLINK, "with one end"));
        link->SetInBehaviorIO(start);
        link->SetOutBehaviorIO(end);
        run.context.DestroyObject(start_goes ? start : end);
    }
    run.records << "@told-of-deletions\n";
    for (CK_CLASSID told = 1; told < CKGetClassCount(); ++told)
        for (CK_CLASSID goes = 1; goes < CKGetClassCount(); ++goes)
            if (CKGetClassDesc(told)->ToBeNotify.IsSet(goes))
                run.records << "  " << CKClassIDToString(told) << ": " << CKClassIDToString(goes) << '\n';
}

// One behavior from every prototype.
void make(Run& run) {
    for (CKBehaviorPrototype* p : run.prototypes)
        static_cast<CKBehavior*>(run.context.CreateObject(CKCID_BEHAVIOR))->InitFromPrototype(p);
}

// Every object with scripts given to the behavior manager and sorted by it: the order of equal priorities.
void sort(Run& run) {
    for (CKBeObject* owner : owners_of_scripts(run.context)) run.context.GetBehaviorManager()->AddObject(owner);
    run.context.GetBehaviorManager()->SortObjects();
}

// What the level's file would hold, and the chunk of every script object for it and without a file. The file itself is
// not written: in the reference too, the world's CKFile::EndSave ends the program with a corrupted heap.
void save(Run& run) {
    // No frame ran, so one script is marked as launched here: that mark is not saved.
    owners_of_scripts(run.context).front()->GetScript(0)->ModifyFlags(CKBEHAVIOR_LAUNCHEDONCE, 0);
    CKFile* file = run.context.CreateCKFile();
    const std::string path = run.out + ".saving";
    check(file->StartSave(const_cast<CKSTRING>(path.c_str())), "save " + path);
    fs::remove(path);
    file->SaveObject(run.context.GetCurrentLevel());
    run.records << "@saved\n";
    for (int i = 0; i < file->m_FileObjects.Size(); ++i)
        run.records << "  object " << i << ": #" << file->m_FileObjects[i].Object << '\n';
    ck_load::dump_chunks(run.context, *file, run.records);
    run.context.DeleteCKFile(file);
}

void old(Run& run) { ck_load::load_old_shapes(run.context, *g_callbacks.out); }

// A file with parameters of the kinds whose values from old files CollisionManager and FloorManager put right after a load,
// each with such a value and with another. It is loaded after the same parameters were made once more beside it, for
// whoever made them, they are put right with the next file. No file of the game has such a value.
void old_values(Run& run) {
    struct { CKGUID type; int old; const char* name; } const kinds[] = {
        {CKPGUID_OBSTACLEPRECISION, 4, "precision"}, {CKPGUID_OBSTACLEPRECISIONBEH, 4, "precision of a block"},
        {CKPGUID_FLOORGEOMETRY, 2, "geometry"}};
    const auto make = [&] {
        CKObjectArray* made = CreateCKObjectArray();
        for (const auto& kind : kinds)
            for (int value : {kind.old, kind.old + 1}) {
                auto* output = run.context.CreateCKParameterOut(const_cast<CKSTRING>(kind.name), kind.type);
                auto* local = run.context.CreateCKParameterLocal(const_cast<CKSTRING>(kind.name), kind.type);
                output->SetValue(&value);
                local->SetValue(&value);
                made->InsertRear(output);
                made->InsertRear(local);
            }
        return made;
    };
    const std::string path = run.out + ".old-values.nmo";
    CKObjectArray* saved = make();
    CKFile* file = run.context.CreateCKFile();
    check(file->StartSave(const_cast<CKSTRING>(path.c_str())), "save " + path);
    file->SaveObjects(saved);
    check(file->EndSave(), "save " + path);
    run.context.DeleteCKFile(file);
    DeleteCKObjectArray(saved);
    DeleteCKObjectArray(make());
    run.last = load_into_level(run.context, path);
    fs::remove(path);
}

void frames(Run& run) { ck_load::run_frames(run.context, run.records); }

void snapshot(Run& run) {
    if (!ck_load::check_snapshots(run.context, std::cerr)) fail("a snapshot did not come back");
}

const std::map<std::string, void (*)(Run&)> kSteps = {
    {"reset", reset}, {"copy", copy}, {"unload", unload}, {"cut", cut}, {"make", make}, {"sort", sort}, {"old", old},
    {"old-values", old_values}, {"save", save}, {"frames", frames}, {"snapshot", snapshot}};

}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) fail("usage: ck_load ROOT OUT FILE... [reset|copy|unload|cut|make|sort|old|old-values|save|frames|snapshot]...");
    const fs::path root = fs::canonical(argv[1]);
    const fs::path out_path = fs::absolute(argv[2]);
    std::ofstream out(out_path, std::ios::binary);
    std::vector<std::string> words(argv + 3, argv + argc);
    for (std::string& word : words)
        if (!kSteps.count(word)) word = fs::canonical(root / word).string();
    if (fs::is_directory(root / "Bin")) fs::current_path(root / "Bin");  // where the game stands

    CKContext& context = start(root);
    const std::vector<CKBehaviorPrototype*> prototypes = ck_load::all_prototypes();
    const ck_load::Functions functions = ck_load::functions_of(prototypes);
    g_callbacks.out = &out;
    watch_callbacks(context, prototypes);

    Run run{context, prototypes, {}, out_path.string(), {}};
    bool composition = true;
    for (std::size_t i = 0; i < words.size(); ++i) {
        const auto step = kSteps.find(words[i]);
        out << "@callbacks of " << i << ' '
            << (step != kSteps.end() ? words[i] : fs::path(words[i]).filename().string()) << '\n';
        const auto began = std::chrono::steady_clock::now();
        if (step != kSteps.end()) step->second(run);
        else run.last = composition ? load_composition(context, words[i]) : load_into_level(context, words[i]);
        composition = false;
        for (const CK_CLASSID cid : {CKCID_BEHAVIOR, CKCID_PARAMETEROUT, CKCID_PARAMETERLOCAL})
            if (!CKNewObjects::IsInOrder(&context, cid))
                fail(std::string("the list of the class ") + CKClassIDToString(cid) + " is not in the order its objects were made");
        std::cerr << words[i] << ": " << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count()
                  << " ms\n";
    }
    out << "@loaded\n  objects: " << run.last.size() << '\n';
    for (std::size_t i = 0; i < run.last.size(); ++i) out << "  object " << i << ": #" << run.last[i] << '\n';
    out << run.records.str();
    ck_load::dump_objects(context, functions, out);
    ck_load::dump_world(context, out);
    ck_load::dump_next_numbers(context, out);
    out << "@end\n";
    out.close();
    if (!out) fail("the dump was not written");
    std::_Exit(0);  // nothing here is about how an engine ends
}
