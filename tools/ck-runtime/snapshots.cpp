// A CK-only client. Exercise both sides of the write boundary.
#include <reck2/CKSnapshotManager.h>
#include <reck2/CKBehaviorRuntime.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace {

#define REQUIRE(test) do { if (!(test)) { \
    std::fprintf(stderr, "line %d: %s (%s)\n", __LINE__, #test, m->GetLastErrorText()); return false; \
} } while (false)

struct Extra final : CKBaseManager, CKSnapshotSupport {
    explicit Extra(CKContext& ck) : CKBaseManager(&ck, CKGUID(1, 91), "extra") { ck.RegisterNewManager(this); }
    int state = 7, loads = 0;
    CKParameter* local = nullptr;
    bool reject = false, fail = false;

    CKBOOL Owns(CKParameter* p) const override { return local == p; }
    CKSTRING Save(CKSnapshotWriter& out) const override {
        return out.Write(&state, sizeof(state)) ? nullptr : "cannot save";
    }
    CKSTRING Check(CKSnapshotReader& in) const override {
        int value;
        in.Read(&value, sizeof(value));
        if (reject) in.Read(&value, 1); // Ignoring an overrun still refuses the load.
        return nullptr;
    }
    CKSTRING Load(CKSnapshotReader& in) override {
        in.Read(&state, sizeof(state));
        return fail ? "commit failed" : nullptr;
    }
    void Loaded() override { ++loads; }
    CKBOOL SameState(CKSnapshotReader& a, CKSnapshotReader& b) override {   // the hundreds are only a way to write it
        int x, y;
        return a.Read(&x, sizeof(x)) && b.Read(&y, sizeof(y)) && x % 100 == y % 100;
    }
};

struct Counter final : CKSnapshotSupport {   // the host's own state
    int value = 0;
    CKBOOL SameState(CKSnapshotReader&, CKSnapshotReader&) override { throw std::bad_alloc(); }
    CKSTRING Save(CKSnapshotWriter& out) const override { out.Write(&value, sizeof(value)); return nullptr; }
    CKSTRING Check(CKSnapshotReader& in) const override { int read; in.Read(&read, sizeof(read)); return nullptr; }
    CKSTRING Load(CKSnapshotReader& in) override { in.Read(&value, sizeof(value)); return nullptr; }
};

// Keeps a list of the blocks of one prototype for as long as the scripts are the same, as the building blocks do, and
// fails the save when the list is not what a walk over all behaviors finds.
struct Listed final : CKSnapshotSupport {
    explicit Listed(CKContext& ck) : context(ck) {}
    CKContext& context;
    const CKGUID mine{77, 1};
    mutable CKQWORD version = 0;
    mutable std::vector<CK_ID> blocks;
    mutable int searches = 0;

    std::vector<CK_ID> search() const {
        std::vector<CK_ID> found;
        const int n = context.GetObjectsCountByClassID(CKCID_BEHAVIOR);
        const CK_ID* ids = context.GetObjectsListByClassID(CKCID_BEHAVIOR);
        for (int i = 0; i < n; ++i) {
            auto* b = static_cast<CKBehavior*>(context.GetObject(ids[i]));
            if (b->IsUsingFunction() && b->GetPrototypeGuid() == mine) found.push_back(ids[i]);
        }
        return found;
    }
    CKSTRING Save(CKSnapshotWriter& out) const override {
        if (version != out.GetBehaviorVersion()) {
            version = out.GetBehaviorVersion();
            blocks = search();
            ++searches;
        }
        return blocks == search() ? nullptr : "the list of blocks is stale";
    }
    CKSTRING Check(CKSnapshotReader&) const override { return nullptr; }
    CKSTRING Load(CKSnapshotReader&) override { return nullptr; }
};

int step(const CKBehaviorContext& context) {
    auto& b = *context.Behavior;
    CKSnapshotResult status;
    static_cast<CKSnapshotManager*>(b.GetAppData())->Save(&status);
    int value = status == CKSNAPSHOT_BUSY ? b.m_Context->Random() : -1;
    b.SetLocalParameterValue(0, &value);
    return CKBR_OK;
}

bool play(CKContext& ck, CKSnapshotManager* m) {
    auto* level = static_cast<CKLevel*>(ck.CreateObject(CKCID_LEVEL, "level"));
    ck.SetCurrentLevel(level);
    auto* group = static_cast<CKGroup*>(ck.CreateObject(CKCID_GROUP, "owner"));
    auto* array = static_cast<CKDataArray*>(ck.CreateObject(CKCID_DATAARRAY, "table"));
    array->InsertColumn(-1, CKARRAYTYPE_STRING, "word");
    array->AddRow();
    array->SetElementStringValue(0, 0, "start");
    group->AddObject(array);
    level->AddObject(group);
    auto* script = static_cast<CKBehavior*>(ck.CreateObject(CKCID_BEHAVIOR, "script"));
    auto* block = static_cast<CKBehavior*>(ck.CreateObject(CKCID_BEHAVIOR, "step"));
    auto* link = static_cast<CKBehaviorLink*>(ck.CreateObject(CKCID_BEHAVIORLINK));
    script->SetType(CKBEHAVIORTYPE_SCRIPT);
    script->UseGraph();
    block->UseFunction();
    block->SetFunction(step);
    block->SetAppData(m);
    block->CreateLocalParameter("result", CKPGUID_INT);
    auto* local = block->CreateLocalParameter("external", CKPGUID_POINTER);
    auto* start = script->CreateInput("start");
    auto* in = block->CreateInput("in");
    link->SetInitialActivationDelay(0);
    link->SetActivationDelay(0);
    REQUIRE(group->AddScript(script) == CK_OK && script->AddSubBehavior(block) == CK_OK);
    REQUIRE(link->SetInBehaviorIO(start) == CK_OK && link->SetOutBehaviorIO(in) == CK_OK);
    REQUIRE(script->AddSubBehaviorLink(link) == CK_OK && ck.Play() == CK_OK);
    ck.GetTimeManager()->SetMinimumDeltaTime(16);
    ck.GetTimeManager()->SetMaximumDeltaTime(16);
    ck.SetRandomSeed(1234);
    REQUIRE(m->Save());
    auto* extra = new Extra(ck);
    local->SetValue(&extra);
    CKSnapshotResult result;
    int rows = 0;
    REQUIRE(m->FindUnsupported([](const CKSnapshotRow& row, void* count) {
        if (!row.supported && row.reason && (row.object || row.manager)) ++*static_cast<int*>(count);
    }, &rows) == CKSNAPSHOT_REFUSED && rows == 2);
    REQUIRE(!m->Save(&result) && result == CKSNAPSHOT_REFUSED);
    REQUIRE(m->AddSupport(extra, extra) == CKSNAPSHOT_OK);
    REQUIRE(!m->Save() && std::strstr(m->GetLastErrorText(), "external"));
    extra->local = local;

    auto type = ck.GetMessageManager()->AddMessageType("go");
    ck.GetMessageManager()->SendMessageSingle(type, group, group);
    auto first = m->Save();
    REQUIRE(first && m->GetSize(first));
    auto run = [&] {
        group->Clear();
        array->RemoveRow(0);
        ++extra->state;
        return ck.Process() == CK_OK ? m->Save() : 0;
    };
    auto next = run();
    int value = -1;
    block->GetLocalParameterValue(0, &value);
    REQUIRE(next && value > 0 && !m->Compare(first, next));
    extra->reject = true;
    REQUIRE(m->Load(first) == CKSNAPSHOT_REFUSED && !extra->loads);
    REQUIRE(m->Compare(next, m->Save()));
    extra->reject = false;
    REQUIRE(m->Load(first, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK && extra->loads == 1);
    REQUIRE(group->GetObject(0) == array && array->GetRowCount() == 1);
    REQUIRE(m->Compare(next, run()));
    extra->state += 100;
    REQUIRE(m->Compare(next, m->Save()));
    script->CreateInput("another");
    REQUIRE(m->Check(first) == CKSNAPSHOT_REFUSED && !m->GetSize(next));

    auto current = m->Save();
    extra->fail = true;
    REQUIRE(current && m->Load(current) == CKSNAPSHOT_LOST);
    REQUIRE(!m->Save(&result) && result == CKSNAPSHOT_LOST);
    return true;
}

bool objects(CKContext& ck, CKSnapshotManager* m, CKSnapshotManager* second) {
    REQUIRE(m && second && !CKCreateSnapshotManager(nullptr, nullptr));
    // Bare CK with the runtime alone. Inserting another manager can rehash
    // the table and change the order in which plugins register attributes.
    const CKGUID order[] = {
        OBJECT_MANAGER_GUID, TIME_MANAGER_GUID, ATTRIBUTE_MANAGER_GUID, PARAMETER_MANAGER_GUID,
        PATH_MANAGER_GUID, CK_BEHAVIOR_RUNTIME_GUID, MESSAGE_MANAGER_GUID, BEHAVIOR_MANAGER_GUID
    };
    REQUIRE(ck.GetManagerCount() == 8 && ck.GetAttributeManager()->GetAttributeCount() == 0);
    for (int i = 0; i < ck.GetManagerCount(); ++i)
        REQUIRE(ck.GetManager(i)->GetGuid() == order[i]);

    auto* stateless = new CKBaseManager(&ck, CKGUID(92, 2), "stateless");
    REQUIRE(ck.RegisterNewManager(stateless) == CK_OK);
    REQUIRE(m->AddSupport(stateless, nullptr) == CKSNAPSHOT_OK);
    auto empty = m->Save();
    auto foreign = second->Save();
    REQUIRE(empty && foreign && m->Load(foreign) == CKSNAPSHOT_REFUSED);
    REQUIRE(second->Free(foreign) == CKSNAPSHOT_OK && !second->GetSize(foreign));
    auto* item = ck.CreateObject(CKCID_OBJECT, "first");
    auto old = ck.GetObjectHandle(item->GetID());
    auto saved = m->Save();
    REQUIRE(saved && m->Load(empty, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK);
    REQUIRE(!ck.GetObjectByHandle(old));
    REQUIRE(m->Load(saved, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK);
    REQUIRE(!ck.GetObjectByHandle(old) && ck.GetObject(old.Id));
    REQUIRE(m->Load(saved, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK);
    ck.DestroyObject(old.Id, CK_DESTROY_FREEID);
    auto* replacement = ck.CreateObject(CKCID_OBJECT, "first");
    REQUIRE(replacement->GetID() == old.Id && !m->Compare(saved, m->Save()));
    REQUIRE(m->Compare(saved, m->Save(), CKSNAPSHOT_ANY_LIFE));
    replacement->SetName("replacement");
    REQUIRE(!m->Compare(saved, m->Save(), CKSNAPSHOT_ANY_LIFE));
    REQUIRE(replacement->GetID() == old.Id);
    auto before = m->Save();
    auto replaced = ck.GetObjectHandle(old.Id);
    REQUIRE(m->Load(saved, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK);
    REQUIRE(!ck.GetObjectByHandle(replaced) && !std::strcmp(ck.GetObject(old.Id)->GetName(), "first"));
    REQUIRE(m->Load(before, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK);
    replacement = ck.GetObject(old.Id);
    REQUIRE(!std::strcmp(replacement->GetName(), "replacement"));
    replacement->SetAppData(m);
    auto held = m->Save();
    REQUIRE(m->Load(saved) == CKSNAPSHOT_REFUSED && std::strstr(m->GetLastErrorText(), "first"));
    REQUIRE(m->Compare(held, m->Save()));
    replacement->SetAppData(nullptr);

    CKParameterTypeDesc type;
    type.Guid = CKGUID(50, 1);
    type.TypeName = "derived address";
    type.DerivedFrom = CKPGUID_POINTER;
    type.DefaultSize = sizeof(void*);
    REQUIRE(ck.GetParameterManager()->RegisterParameterType(&type) == CK_OK);
    auto* custom = ck.CreateCKParameterLocal("derived", type.Guid);
    custom->SetValue(&replacement);
    REQUIRE(!m->Save() && std::strstr(m->GetLastErrorText(), "derived"));
    CKObject* zero = nullptr;
    custom->SetValue(&zero);

    auto* table = static_cast<CKDataArray*>(ck.CreateObject(CKCID_DATAARRAY, "rows"));
    table->InsertColumn(-1, CKARRAYTYPE_PARAMETER, "number", CKPGUID_INT);
    auto none = m->Save();
    table->AddRow();
    int number = 42;
    REQUIRE(table->SetElementValue(0, 0, &number));
    auto one = m->Save();
    REQUIRE(none && one && m->Load(none, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK);
    REQUIRE(!table->GetRowCount() && m->Load(one, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK);
    int restored = 0;
    REQUIRE(table->GetRowCount() == 1 && table->GetElementValue(0, 0, &restored) && restored == number);
    auto* cell = reinterpret_cast<CKParameterOut*>(*table->GetElement(0, 0));
    auto* other = ck.CreateObject(CKCID_DATAARRAY, "other rows");
    one = m->Save();
    cell->SetOwner(other);
    REQUIRE(one && m->Check(one) == CKSNAPSHOT_REFUSED && std::strstr(m->GetLastErrorText(), "its owner"));
    cell->SetOwner(table);
    table->RemoveRow(0);
    REQUIRE(m->Load(one, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK);

    CKDeferredDeletion pending{};
    auto& queue = ck.m_ObjectManager->m_DeferredDeletions[0];
    queue.PushBack(&pending);
    CKSnapshotResult status;
    auto busy = m->Save(&status);
    queue.PopBack();
    REQUIRE(!busy && status == CKSNAPSHOT_BUSY);
    delete stateless;
    REQUIRE(m->Check(before) == CKSNAPSHOT_REFUSED);
    auto prior = m->Save();
    REQUIRE(prior && ck.ClearAll() == CK_OK && !m->GetSize(prior));
    std::unique_ptr<CKSnapshotManager, decltype(&CKDestroySnapshotManager)> limited(
        CKCreateSnapshotManager(&ck, "nothing"), CKDestroySnapshotManager);
    m = limited.get();
    REQUIRE(m && m->AddSupport(CKGetBehaviorRuntime(&ck), nullptr) == CKSNAPSHOT_OK);
    bool random = true;
    m->GetCapabilities([](const CKSnapshotRow& row, void* out) {
        if (!std::strcmp(row.aspect, "random")) *static_cast<bool*>(out) = row.supported != FALSE;
    }, &random);
    REQUIRE(!random);
    Counter host;
    REQUIRE(m->AddSupport(nullptr, &host) == CKSNAPSHOT_OK && m->AddSupport(nullptr, &host) == CKSNAPSHOT_REFUSED);
    REQUIRE(m->AddSupport(nullptr, nullptr) == CKSNAPSHOT_REFUSED);
    auto counted = m->Save();
    host.value = 7;
    REQUIRE(counted && m->Load(counted, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK && host.value == 0);
    auto number_only = m->Save();
    ck.SetRandomSeed(123);
    REQUIRE(number_only && m->Load(number_only) == CKSNAPSHOT_OK && ck.GetRandomSeed() == 123);
    ck.SetCurrentLevel(static_cast<CKLevel*>(ck.CreateObject(CKCID_LEVEL, "another")));
    REQUIRE(m->Load(number_only) == CKSNAPSHOT_REFUSED);
    return true;
}

// Every edit of the behaviors between two saves reaches a list that was kept.
bool lists(CKContext& ck, CKSnapshotManager* m) {
    Listed listed(ck);
    REQUIRE(m->AddSupport(nullptr, &listed) == CKSNAPSHOT_OK);
    auto block = [&](CKGUID prototype) {
        auto* b = static_cast<CKBehavior*>(ck.CreateObject(CKCID_BEHAVIOR, "block"));
        b->UseFunction();
        b->SetPrototypeGuid(prototype);
        return b;
    };
    auto saves = [&](size_t count) { return m->Save() && listed.blocks.size() == count; };
    REQUIRE(saves(0));
    auto* a = block(listed.mine);
    REQUIRE(saves(1));
    auto* other = block(CKGUID(77, 2));
    REQUIRE(saves(1));
    other->SetPrototypeGuid(listed.mine);
    REQUIRE(saves(2));
    a->UseGraph();
    REQUIRE(saves(1));
    a->UseFunction();
    a->SetPrototypeGuid(listed.mine);
    REQUIRE(saves(2));
    auto* copy = static_cast<CKBehavior*>(ck.CopyObject(a));
    REQUIRE(copy && saves(3));
    ck.DestroyObject(other);
    REQUIRE(saves(2));

    std::string path = (std::filesystem::temp_directory_path() / "reck2-listed.nmo").string();
    auto* file = ck.CreateCKFile();
    auto* loaded = CreateCKObjectArray();
    REQUIRE(file->StartSave(path.data()) == CK_OK);
    file->SaveObject(a);
    REQUIRE(file->EndSave() == CK_OK && file->Load(path.data(), loaded) == CK_OK && saves(3));
    DeleteCKObjectArray(loaded);
    ck.DeleteCKFile(file);
    std::filesystem::remove(path);

    // What runs is not part of the list, and a quiet frame needs no search.
    const int searches = listed.searches;
    a->Activate(TRUE, FALSE);
    REQUIRE(ck.Process() == CK_OK && saves(3) && listed.searches == searches);

    // Members of a scene come and go in one table.
    auto* level = ck.GetCurrentLevel();
    auto* here = static_cast<CKGroup*>(ck.CreateObject(CKCID_GROUP, "here"));
    auto* later = static_cast<CKGroup*>(ck.CreateObject(CKCID_GROUP, "later"));
    auto* scene = level->GetLevelScene();
    level->AddObject(here);
    auto first = m->Save();
    level->RemoveObject(here);
    level->AddObject(later);
    auto second = m->Save();
    REQUIRE(first && second && !m->Compare(first, second));
    REQUIRE(m->Load(first, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK && here->IsInScene(scene) && !later->IsInScene(scene));
    REQUIRE(m->Load(second, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK && !here->IsInScene(scene) && later->IsInScene(scene));

    // They keep their order, which goes by who came last, and by how large the table has grown.
    const auto order = [&] {
        std::vector<CK_ID> ids;
        for (auto it = scene->GetObjectIterator(); !it.End(); it++) ids.push_back(it.GetObjectID());
        return ids;
    };
    std::vector<CKGroup*> many;
    for (int i = 0; i < 300; ++i) many.push_back(static_cast<CKGroup*>(ck.CreateObject(CKCID_GROUP, "many")));
    for (int i = 0; i < 300; i += 32) level->AddObject(many[i]);   // of one bucket, as long as the table is small
    first = m->Save();
    const auto before = order();
    for (int i = 0; i < 300; i += 32) level->RemoveObject(many[i]);
    for (int i = 288; i >= 0; i -= 32) level->AddObject(many[i]);
    second = m->Save();
    const auto after = order();
    REQUIRE(first && second && before != after && !m->Compare(first, second));
    REQUIRE(m->Load(first, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK && order() == before);
    REQUIRE(m->Load(second, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK && order() == after);
    for (auto* group : many) level->AddObject(group);
    const auto grown = order();
    auto third = m->Save();
    REQUIRE(third && m->Load(first, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK && order() == before);
    REQUIRE(m->Load(third, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK && order() == grown);
    return true;
}

// What a snapshot is refused for is looked at again only when something says that it changed: each of these has to.
bool guarded(CKContext& ck) {
    std::unique_ptr<CKSnapshotManager, decltype(&CKDestroySnapshotManager)> m(CKCreateSnapshotManager(&ck, "nothing"),
                                                                              CKDestroySnapshotManager);
    REQUIRE(m && m->AddSupport(CKGetBehaviorRuntime(&ck), nullptr) == CKSNAPSHOT_OK);
    auto& attributes = *ck.GetAttributeManager();
    auto& messages = *ck.GetMessageManager();
    auto* level = static_cast<CKLevel*>(ck.GetCurrentLevel());
    auto* scene = level->GetLevelScene();
    auto* table = static_cast<CKDataArray*>(ck.CreateObject(CKCID_DATAARRAY, "guarded"));
    table->InsertColumn(-1, CKARRAYTYPE_INT, "a");
    table->InsertColumn(-1, CKARRAYTYPE_FLOAT, "b");
    const auto type = attributes.RegisterNewAttributeType("guarded", CKGUID());
    const auto message = messages.AddMessageType("guarded");
    REQUIRE(table->SetAttribute(type));
    CKBehavior* scripts[2];
    for (auto*& script : scripts) {
        script = static_cast<CKBehavior*>(ck.CreateObject(CKCID_BEHAVIOR, "guarded"));
        script->SetType(CKBEHAVIORTYPE_SCRIPT);
        script->UseGraph();
        REQUIRE(table->AddScript(script) == CK_OK);
    }
    const auto saved = m->Save();
    REQUIRE(saved && m->Load(saved) == CKSNAPSHOT_OK);
    const auto refused = [&](const char* why) {
        return m->Check(saved) == CKSNAPSHOT_REFUSED && std::strstr(m->GetLastErrorText(), why);
    };
    table->SetColumnName(1, "c");
    REQUIRE(refused("array columns"));
    table->SetColumnName(1, "b");
    REQUIRE(m->Check(saved) == CKSNAPSHOT_OK);
    table->MoveColumn(0, -1);
    REQUIRE(refused("array columns"));
    table->MoveColumn(1, 0);
    table->SetColumnType(0, CKARRAYTYPE_FLOAT);
    REQUIRE(refused("array columns"));
    table->SetColumnType(0, CKARRAYTYPE_INT);
    table->InsertColumn(-1, CKARRAYTYPE_INT, "d");
    REQUIRE(refused("array columns"));
    table->RemoveColumn(2);
    messages.RenameMessageType(message, "renamed");
    REQUIRE(refused("message types"));
    messages.RenameMessageType(message, "guarded");
    REQUIRE(m->Check(saved) == CKSNAPSHOT_OK);
    level->AddObject(table);   // the list of an attribute has the members of the current scene
    REQUIRE(table->IsInScene(scene) && refused("attributes"));
    level->RemoveObject(table);
    REQUIRE(m->Check(saved) == CKSNAPSHOT_OK);
    table->RemoveAttribute(type);
    REQUIRE(m->Check(saved) == CKSNAPSHOT_REFUSED);
    table->SetAttribute(type);
    REQUIRE(m->Check(saved) == CKSNAPSHOT_OK);
    table->RemoveScript(scripts[0]->GetID());
    REQUIRE(m->Check(saved) == CKSNAPSHOT_REFUSED);
    table->AddScript(scripts[0]);   // now the last one
    REQUIRE(m->Check(saved) == CKSNAPSHOT_REFUSED);
    messages.AddMessageType("another");
    const auto now = m->Save();
    REQUIRE(now && m->Load(now, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK);
    return true;
}

// A host's own class may use what CKBeObject has for it.
struct Kept : CKBeObject {
    static auto& priority(CKBeObject& o) { return o.*&Kept::m_Priority; }
    static auto& waiting(CKBeObject& o) { return o.*&Kept::m_Waiting; }
    static auto& time(CKBeObject& o) { return o.*&Kept::m_LastExecutionTime; }
};

// A description of a scene's member is a value: a copy has flags of its own.
bool descriptions(CKSnapshotManager* m, CKScene& scene, CKSceneObject* object) {
    auto* const there = scene.GetSceneObjectDesc(object);
    const CKDWORD was = there->m_Flags;
    CKSceneObjectDesc copy = *there, made(object, nullptr, was);
    REQUIRE(copy == *there && made == copy && copy.m_Global == was);
    copy.m_Flags = 0;
    REQUIRE(there->m_Global == was && copy != *there);
    there->m_Global = CK_SCENEOBJECT_START_LEAVE;
    REQUIRE(there->m_Flags == CK_SCENEOBJECT_START_LEAVE && made.m_Flags == was);
    *there = made;
    REQUIRE(there->m_Flags == was && scene.GetObjectFlags(object) == (CK_SCENEOBJECT_FLAGS) was);
    made.Init(object);
    REQUIRE(made.m_Object == object->GetID() && made.m_Flags == (CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET));
    return true;
}

// The flag word of a parameter has the bits of its script, whoever asks.
bool parameter_flags(CKSnapshotManager* m, CKContext& ck) {
    auto* const p = static_cast<CKParameterOut*>(ck.CreateObject(CKCID_PARAMETEROUT, "flags"));
    CKObject* const o = p;
    o->m_ObjectFlags |= CK_PARAMETEROUT_SETTINGS;
    REQUIRE((p->GetObjectFlags() & CK_PARAMETEROUT_SETTINGS) && (p->m_ObjectFlags & CK_PARAMETEROUT_SETTINGS));
    p->m_ObjectFlags &= ~CK_PARAMETEROUT_SETTINGS;
    REQUIRE(!(o->m_ObjectFlags & CK_PARAMETEROUT_SETTINGS) && o->m_ObjectFlags == p->GetObjectFlags());
    return ck.DestroyObject(p) == CK_OK;
}

// What lies in the world's memory comes back with it, and every write of it has its mark: the complete copy makes the next
// Save look for one without.
bool memory(CKContext& ck) {
    std::unique_ptr<CKSnapshotManager, decltype(&CKDestroySnapshotManager)> m(CKCreateSnapshotManager(&ck, "nothing+whole"),
                                                                              CKDestroySnapshotManager);
    REQUIRE(m && m->AddSupport(CKGetBehaviorRuntime(&ck), nullptr) == CKSNAPSHOT_OK);
    auto* level = ck.GetCurrentLevel();
    auto* scene = level->GetLevelScene();
    auto* table = static_cast<CKDataArray*>(ck.CreateObject(CKCID_DATAARRAY, "kept"));
    auto* group = static_cast<CKGroup*>(ck.CreateObject(CKCID_GROUP, "kept"));
    table->InsertColumn(-1, CKARRAYTYPE_INT, "number");
    table->InsertColumn(-1, CKARRAYTYPE_STRING, "text");
    table->InsertColumn(-1, CKARRAYTYPE_PARAMETER, "parameter", CKPGUID_INT);
    level->AddObject(group);
    for (int i = 0; i < 40; ++i) {
        table->InsertRow();
        int number = 40 - i;
        table->SetElementValue(i, 0, &number);
        table->SetElementStringValue(i, 1, const_cast<CKSTRING>(std::to_string(number).c_str()));
        table->SetElementValue(i, 2, &number);
    }
    REQUIRE(descriptions(m.get(), *scene, group) && parameter_flags(m.get(), ck));
    const auto member = [&]() -> CKSceneObjectDesc& { return *scene->GetSceneObjectDesc(group); };
    const auto state = [&] {
        std::string all = std::to_string(group->GetObjectFlags()) + ' ' + std::to_string(group->GetLastExecutionTime()) + ' ' + std::to_string(scene->GetObjectFlags(group)) + ' ' + std::to_string(table->GetKeyColumn()) + ' ' +
                          std::to_string(group->GetPriority()) + ' ' + std::to_string(group->IsWaitingForMessages()) + ' ' +
                          std::to_string(group->GetObjectCount()) + ' ' + std::to_string(group->GetLastFrameMessageCount());
        for (int r = 0; r < table->GetRowCount(); ++r)
            for (int c = 0; c < 3; ++c) {
                char text[64] = {};
                table->GetElementStringValue(r, c, text, sizeof(text));
                all += std::string(" ") + text;
            }
        return all;
    };
    CKDataRow* const row = table->GetRow(11);
    const auto saved = m->Save();
    const auto was = state();
    REQUIRE(saved);
    int number = 1000;
    const std::function<void()> writes[] = {
        [&] { scene->ModifyObjectFlags(group, CK_SCENEOBJECT_START_LEAVE, 0); },
        [&] { scene->SetObjectFlags(group, CK_SCENEOBJECT_START_LEAVE); },
        [&] { table->SetElementValue(7, 0, &number); },
        [&] { table->SetElementStringValue(8, 0, const_cast<CKSTRING>("77")); },
        [&] { *table->GetElement(9, 0) = 78; },
        // As a host writes to the array itself, for CK2's own types.
        [&] { (*table->GetRow(10))[0] = 79; },
        [&] { (*row)[0] = 80; },
        [&] { for (CKUINTPTR* cell = row->Begin(); cell != row->Begin() + 1; ++cell) *cell = 81; },
        [&] { std::swap((*row)[2], (*table->GetRow(12))[2]); },
        [&] { row->Swap(*table->GetRow(12)); },
        [&] { std::swap(table->m_DataMatrix[1], table->m_DataMatrix[30]); },
        [&] { table->m_DataMatrix.PushBack(table->m_DataMatrix.PopBack()); table->m_DataMatrix.Move(table->m_DataMatrix.Begin(), table->m_DataMatrix.End() - 1); },
        [&] { table->m_DataMatrix.Insert(3, table->m_DataMatrix.PopBack()); },
        [&] { table->m_KeyColumn = 0; },
        [&] { *&table->m_KeyColumn = 2; },
        [&] { table->SetElementStringValue(7, 1, const_cast<CKSTRING>("a text that is longer than the one before")); },
        [&] { table->SetElementValue(7, 1, nullptr); },
        [&] { table->SetElementValue(7, 2, &number); },
        [&] { table->ColumnTransform(0, CKADD, 3); },
        [&] { table->Sort(0, TRUE); },
        [&] { table->MoveRow(3, 20); },
        [&] { table->MoveRow(20, 3); },
        [&] { table->MoveRow(3, -1); },
        [&] { table->SwapRows(1, 2); },
        [&] { table->RemoveRow(5); },
        [&] { table->InsertRow(9); },
        [&] { for (int i = 0; i < 300; ++i) table->AddRow(); },
        [&] { table->Clear(); },
        [&] { table->SetKeyColumn(1); },
        [&] { group->SetPriority(12); },
        [&] { group->SetAsWaitingForMessages(); },
        [&] { Kept::priority(*group) += 3; },
        [&] { *&Kept::priority(*group) = 5; },
        [&] { ++Kept::waiting(*group); },
        [&] { Kept::time(*group) = 0.5f; },
        [&] { member().m_Flags = CK_SCENEOBJECT_START_LEAVE; },
        [&] { member().m_Global |= CK_SCENEOBJECT_START_LEAVE; },
        [&] { *&member().m_Global = CK_SCENEOBJECT_START_LEAVE; },
        [&] { member() = CKSceneObjectDesc(group, nullptr, CK_SCENEOBJECT_START_LEAVE); },
        [&] { group->m_ObjectFlags ^= CK_OBJECT_VISIBLE; },
        [&] { *&group->m_ObjectFlags ^= CK_OBJECT_VISIBLE; },
        [&] { group->AddObject(table); },
    };
    for (const auto& write : writes) {
        write();
        const auto now = state();
        const auto changed = m->Save();   // refused if it finds a write without a mark
        REQUIRE(changed && !m->Compare(saved, changed));
        REQUIRE(m->Load(saved, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK && state() == was);
        REQUIRE(m->Compare(saved, m->Save()));
        REQUIRE(m->Load(changed, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK && state() == now);
        REQUIRE(m->Load(saved) == CKSNAPSHOT_OK && state() == was);
    }
    // Groups that are made again, in a memory that came another way, have their state where the snapshot has it.
    std::vector<CK_ID> born;
    for (int i = 0; i < 100; ++i) {
        auto* late = static_cast<CKGroup*>(ck.CreateObject(CKCID_GROUP, "late"));
        level->AddObject(late);
        late->SetPriority(i);
        born.push_back(late->GetID());
    }
    const auto later = m->Save();
    REQUIRE(later && m->Load(saved, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK && !ck.GetObject(born[0]));
    for (int i = 0; i < 300; ++i) table->AddRow();
    REQUIRE(m->Load(later, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK);
    for (int i = 0; i < 100; ++i) {
        auto* late = static_cast<CKGroup*>(ck.GetObject(born[i]));
        REQUIRE(late->GetPriority() == i && late->IsInScene(scene));
        late->SetPriority(i + 1);
        scene->DeActivate(late);
    }
    REQUIRE(m->Save() && m->Load(later, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK);
    for (int i = 0; i < 100; ++i) REQUIRE(static_cast<CKGroup*>(ck.GetObject(born[i]))->GetPriority() == i);
    // The order that XArray::Move gives: in front of the row that is named, and at the end for -1.
    const auto order = [&] {
        std::vector<int> all;
        for (int r = 0; r < 5; ++r) all.push_back(static_cast<int>(*table->GetElement(r, 0)));
        return all;
    };
    table->MoveRow(0, 3);
    REQUIRE((order() == std::vector{39, 38, 40, 37, 36}));
    table->MoveRow(2, 0);
    REQUIRE((order() == std::vector{40, 39, 38, 37, 36}));
    return m->Load(saved, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK && state() == was;
}

// The complete copy names a change that no record of a snapshot has.
bool whole(CKContext& ck, const char* needs, bool finds) {
    std::unique_ptr<CKSnapshotManager, decltype(&CKDestroySnapshotManager)> m(CKCreateSnapshotManager(&ck, needs),
                                                                              CKDestroySnapshotManager);
    REQUIRE(m && m->AddSupport(CKGetBehaviorRuntime(&ck), nullptr) == CKSNAPSHOT_OK);
    auto* array = static_cast<CKDataArray*>(ck.CreateObject(CKCID_DATAARRAY, "scores"));
    auto saved = m->Save();
    REQUIRE(saved && m->Load(saved, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK);
    array->SetName("points");
    REQUIRE(m->Load(saved, CKSNAPSHOT_VERIFY) == (finds ? CKSNAPSHOT_LOST : CKSNAPSHOT_OK));
    return !finds || (std::strstr(m->GetLastErrorText(), "scores") && std::strstr(m->GetLastErrorText(), "m_Name"));
}

// A support that fails while it compares may have left another state in the world.
bool comparing(CKContext& ck) {
    std::unique_ptr<CKSnapshotManager, decltype(&CKDestroySnapshotManager)> m(CKCreateSnapshotManager(&ck, "nothing"),
                                                                              CKDestroySnapshotManager);
    Counter host;
    REQUIRE(m && m->AddSupport(CKGetBehaviorRuntime(&ck), nullptr) == CKSNAPSHOT_OK);
    REQUIRE(m->AddSupport(nullptr, &host) == CKSNAPSHOT_OK);
    auto a = m->Save();
    ++host.value;
    auto b = m->Save();
    REQUIRE(a && b && !m->Compare(a, 0) && m->Check(a) == CKSNAPSHOT_OK);
    REQUIRE(!m->Compare(a, b) && m->Check(a) == CKSNAPSHOT_LOST);
    return true;
}

// The service that the cases below ask.
struct Service {
    std::unique_ptr<CKSnapshotManager, decltype(&CKDestroySnapshotManager)> m;
    Service(CKContext& ck, const char* needs) : m(CKCreateSnapshotManager(&ck, needs), CKDestroySnapshotManager) {
        if (m) m->AddSupport(CKGetBehaviorRuntime(&ck), nullptr);
    }
};

// The next frame would delete what a load has just put back.
bool pending_dynamic(CKContext& ck) {
    const Service service(ck, "nothing");
    auto* m = service.m.get();
    const auto saved = m->Save();
    REQUIRE(saved);
    ck.DestroyAllDynamicObjects();
    CKSnapshotResult status;
    const bool refused = !m->Save(&status) && status == CKSNAPSHOT_BUSY && m->Load(saved) == CKSNAPSHOT_BUSY;
    REQUIRE(ck.m_ObjectManager->PostProcess() == CK_OK && refused);
    REQUIRE(m->Save());
    return true;
}

// An object that is made again has an empty name or none, as it had.
bool empty_names(CKContext& ck) {
    const Service service(ck, "nothing");
    auto* m = service.m.get();
    const CK_ID named = ck.CreateObject(CKCID_OBJECT, const_cast<CKSTRING>(""))->GetID();
    const CK_ID nameless = ck.CreateObject(CKCID_OBJECT)->GetID();
    REQUIRE(ck.GetObject(named)->GetName() && !ck.GetObject(nameless)->GetName());
    const auto saved = m->Save();
    for (const CK_ID key : {named, nameless}) ck.DestroyObject(key, CK_DESTROY_FREEID);
    REQUIRE(saved && m->Load(saved, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK);
    REQUIRE(ck.GetObject(named)->GetName() && !*ck.GetObject(named)->GetName() && !ck.GetObject(nameless)->GetName());
    return true;
}

// A cell of an array that belonged to somebody else at the save.
bool owner_then(CKContext& ck) {
    const Service service(ck, "nothing");
    auto* m = service.m.get();
    auto* table = static_cast<CKDataArray*>(ck.CreateObject(CKCID_DATAARRAY, "owner"));
    table->InsertColumn(-1, CKARRAYTYPE_PARAMETER, "number", CKPGUID_INT);
    table->AddRow();
    int number = 1;
    table->SetElementValue(0, 0, &number);
    auto* cell = reinterpret_cast<CKParameterOut*>(*table->GetElement(0, 0));
    cell->SetOwner(ck.CreateObject(CKCID_DATAARRAY, "other owner"));
    const auto saved = m->Save();
    REQUIRE(saved && m->Check(saved) == CKSNAPSHOT_OK);
    cell->SetOwner(table);
    REQUIRE(m->Check(saved) == CKSNAPSHOT_REFUSED && std::strstr(m->GetLastErrorText(), "its owner"));
    return true;
}

// The complete copy has the activity an object begins with, not only that there is one.
bool first_activity(CKContext& ck) {
    const Service service(ck, "nothing+whole");
    auto* m = service.m.get();
    auto* group = static_cast<CKGroup*>(ck.CreateObject(CKCID_GROUP, "activity"));
    auto& objects = *ck.m_ObjectManager;
    objects.AddSingleObjectActivity(group, CK_SCENEOBJECT_START_ACTIVATE);
    const auto saved = m->Save();
    REQUIRE(saved && m->Load(saved, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_OK);
    objects.AddSingleObjectActivity(group, CK_SCENEOBJECT_START_DEACTIVATE);
    REQUIRE(m->Load(saved, CKSNAPSHOT_VERIFY) == CKSNAPSHOT_LOST);
    REQUIRE(std::strstr(m->GetLastErrorText(), "m_SingleObjectActivities"));
    return true;
}

// An object of no context has nobody to tell of a write.
bool no_context() {
    CKObject object(nullptr);
    *&object.m_ObjectFlags ^= CK_OBJECT_VISIBLE;
    return !object.IsVisible();
}

// Two snapshots are compared by the objects that they have, whoever lives now.
bool compared_later(CKContext& ck) {
    const Service service(ck, "nothing");
    auto* m = service.m.get();
    auto* group = static_cast<CKGroup*>(ck.CreateObject(CKCID_GROUP, "compared"));
    const auto a = m->Save();
    group->SetAsWaitingForMessages();
    const auto b = m->Save();
    REQUIRE(a && b && !m->Compare(a, b));
    ck.DestroyObject(group);
    REQUIRE(!m->Compare(a, b) && std::strstr(m->GetLastErrorText(), "waiting of compared"));
    for (int i = 0; i < 300; ++i) ck.CreateObject(CKCID_GROUP, "came later");   // the snapshots have no place for them
    REQUIRE(!m->Compare(a, b) && m->Compare(a, a));
    return true;
}

}  // namespace

int main() {
    if (CKStartUp() != CK_OK) return 1;
    CKContext *a = nullptr, *b = nullptr;
    bool ok = CKCreateContext(&a, nullptr, 0, 0) == CK_OK && CKCreateContext(&b, nullptr, 0, 0) == CK_OK &&
              a->GetManagerCount() == 8 && a->GetAttributeManager()->GetAttributeCount() == 0;
    auto* first = CKCreateSnapshotManager(a, nullptr);
    auto* second = CKCreateSnapshotManager(b, nullptr);
    ok = ok && first && second &&
         first->AddSupport(CKGetBehaviorRuntime(a), nullptr) == CKSNAPSHOT_OK &&
         second->AddSupport(CKGetBehaviorRuntime(b), nullptr) == CKSNAPSHOT_OK &&
         objects(*a, first, second) && lists(*a, first) && whole(*a, "nothing", false) && whole(*a, "nothing+whole", true) &&
         comparing(*a) && guarded(*a) && memory(*a) &&
         pending_dynamic(*a) && empty_names(*a) && owner_then(*a) && first_activity(*a) && no_context() && compared_later(*a) &&
         play(*b, second);
    CKDestroySnapshotManager(second);
    if (b) CKCloseContext(b);
    if (a) CKCloseContext(a);
    // A stale host call must not follow a pointer into the closed context.
    CKSnapshotResult status{};
    ok = ok && !first->Save(&status) && status == CKSNAPSHOT_REFUSED;
    CKDestroySnapshotManager(first);
    CKShutdown();
    return ok ? 0 : 1;
}
