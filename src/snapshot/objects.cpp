#include "world.hpp"
#include "../classes/access.hpp"

namespace reck2::snapshot {

std::string label(CK_ID key, const char* name) {
    return (name && *name ? std::string(name) : "object") + " #" + std::to_string(key);
}

namespace {

std::vector<CK_ID> copy(XObjectArray& list) {
    if (!list.Size()) return {};
    return {list.Begin(), list.End()};
}

void assign(XObjectArray& list, const std::vector<CK_ID>& ids) {
    list.Resize(static_cast<int>(ids.size()));
    if (!ids.empty()) std::copy(ids.begin(), ids.end(), list.Begin());
}

// CK appends a registration and compacts a deletion without reordering
// survivors. Even a replacement with the same ID changes the tail lifetime.
// Rebuild only changed classes. A restore also drops the affected cache.
void refresh(World& world) {
    auto& ck = world.ck;
    auto& lists = ck.m_ObjectManager->m_ClassLists;
    world.directory.resize(lists.Size());
    for (int c = 0; c < lists.Size(); ++c) {
        auto& list = lists[c];
        auto& previous = world.directory[c];
        if (previous && static_cast<size_t>(list.Size()) == previous->ids.size() &&
            (!list.Size() || ck.GetObjectHandle(list.Back()).Lifetime == previous->tail))
            continue;

        auto now = std::make_shared<ClassList>();
        now->ids = copy(list);
        now->lives.reserve(list.Size());
        now->names.reserve(list.Size());
        for (auto key : now->ids) {
            auto* object = ck.GetObject(key);
            if (!object || object->GetClassID() != c) throw std::runtime_error("inconsistent CK class list");
            now->tail = ck.GetObjectHandle(key).Lifetime;
            auto it = world.restored.find(key);
            now->lives.push_back(it != world.restored.end() && it->second.native == now->tail
                                     ? it->second.original : now->tail);
            auto name = object->GetName();
            if (!name || !*name) name = CKClassIDToString(c);
            now->names.emplace_back(name ? name : "");
        }
        previous = std::move(now);
    }
}

// Script execution bits and values belong to EngineSnapshots. Static
// declarations are part of the script layout.
bool script(int c) {
    return c == CKCID_BEHAVIOR || c == CKCID_BEHAVIORIO || c == CKCID_BEHAVIORLINK ||
           c == CKCID_PARAMETERLOCAL || c == CKCID_PARAMETER || c == CKCID_PARAMETERIN ||
           c == CKCID_PARAMETEROPERATION;
}

template<class F>
void world_objects(CKContext& ck, const Directory& classes, F visit) {
    for (int c = 1; c < classes.size(); ++c)
        if (!script(c))
            for (auto key : classes[c]->ids) visit(*ck.GetObject(key));
}

// A table owns its ordinary parameter cells. A shortcut, a parameter
// with destinations or an indirect value needs more than this recipe.
void recipes(CKContext& ck, std::map<CK_ID, Recipe>& out) {
    auto& plain = ck.m_ObjectManager->m_ClassLists[CKCID_OBJECT];
    for (int i = 0; i < plain.Size(); ++i) {
        auto* object = ck.GetObject(plain[i]);
        if (!object->GetAppData() && !(object->GetObjectFlags() & CK_OBJECT_NAMESHARED))
            out.emplace(plain[i], Recipe{object->GetName() ? object->GetName() : "", 0, CKGUID()});
    }
    each<CKDataArray>(ck, CKCID_DATAARRAY, [&](CKDataArray& a) {
        for (int c = 0; c < a.GetColumnCount(); ++c) {
            if (a.GetColumnType(c) != CKARRAYTYPE_PARAMETER) continue;
            auto g = a.GetColumnParameterGuid(c);
            auto& types = *ck.GetParameterManager();
            auto* type = types.GetParameterTypeDescription(g);
            if (!type || (!own::fixed_size(*type) && g != CKPGUID_STRING) ||
                own::EngineSnapshots::indirect_parent(types, type)) continue;
            for (int r = 0; r < a.GetRowCount(); ++r) {
                auto* p = reinterpret_cast<CKParameterOut*>((*a.m_DataMatrix[r])[c]);
                if (!p || p->GetClassID() != CKCID_PARAMETEROUT || p->GetOwner() != &a ||
                    p->GetGUID() != g || p->GetDestinationCount() || p->GetAppData() ||
                    own::Access::value(*p).kind == own::ValueKind::Address ||
                    (p->GetObjectFlags() & CK_OBJECT_NAMESHARED) ||
                    (g != CKPGUID_STRING && p->GetDataSize() != type->DefaultSize)) continue;
                out.emplace(p->GetID(), Recipe{p->GetName() ? p->GetName() : "", a.GetID(), g});
            }
        }
    });
}

}  // namespace

void unsupported_objects(CKContext& ck, Issues& issues) {
    auto& lists = ck.m_ObjectManager->m_ClassLists;
    for (int c = 1; c < lists.Size(); ++c) {
        if (!lists[c].Size() || script(c)) continue;
        switch (c) {
        case CKCID_OBJECT: case CKCID_PARAMETEROUT: case CKCID_SCENEOBJECT: case CKCID_BEOBJECT:
        case CKCID_LEVEL: case CKCID_SCENE: case CKCID_GROUP: case CKCID_DATAARRAY: case CKCID_WAVESOUND:
        case CKCID_RENDERCONTEXT: case CKCID_MATERIAL: case CKCID_MESH: case CKCID_TEXTURE:
        case CKCID_2DENTITY: case CKCID_SPRITE: case CKCID_SPRITETEXT:
        case CKCID_3DENTITY: case CKCID_3DOBJECT: case CKCID_SPRITE3D:
        case CKCID_LIGHT: case CKCID_TARGETLIGHT: case CKCID_CAMERA: case CKCID_TARGETCAMERA:
        case CKCID_CURVEPOINT: case CKCID_CURVE: case CKCID_OBJECTANIMATION: case CKCID_KEYEDANIMATION:
            continue;
        }
        for (int i = 0; i < lists[c].Size(); ++i)
            issues.push_back({ck.GetObject(lists[c][i]), nullptr, "unsupported class " + std::to_string(c)});
    }
}

void take_objects(World& world, Objects& into) {
    refresh(world);
    auto& om = *world.ck.m_ObjectManager;
    into.classes = world.directory;
    recipes(world.ck, into.recipes);
    into.last = om.m_ObjectCount;
    into.free = copy(om.m_FreeObjectIDs);
    into.dynamic = copy(om.m_DynamicObjects);
    world_objects(world.ck, into.classes, [&](CKObject& object) {
        into.flags.push_back(object.GetObjectFlags() & ~CK_OBJECT_NAMESHARED);
    });
}

std::string check_objects(World& world, const Objects& from, Changes& changes) {
    refresh(world);
    if (world.directory.size() != from.classes.size()) return "registered classes changed";
    std::map<CK_ID, Recipe> current;
    recipes(world.ck, current);
    for (int c = 1; c < world.directory.size(); ++c) {
        if (world.directory[c] == from.classes[c]) continue;
        auto& saved = *from.classes[c];
        auto& live = *world.directory[c];
        if (live.ids == saved.ids && live.lives == saved.lives) continue;

        std::vector<CKQWORD> present(world.ck.m_ObjectManager->m_ObjectCount + 1);
        for (size_t i = 0; i < live.ids.size(); ++i) present[live.ids[i]] = live.lives[i];
        for (size_t i = 0; i < saved.ids.size(); ++i) {
            CK_ID key = saved.ids[i];
            if (key < present.size() && present[key] == saved.lives[i]) {
                present[key] = 0;
                continue;
            }
            if (world.ck.GetObject(key)) {
                auto reason = label(key, saved.names[i].c_str());
                if (auto it = from.recipes.find(key); it != from.recipes.end() && it->second.array) {
                    if (auto* a = world.ck.GetObject(it->second.array))
                        reason += " in " + label(a->GetID(), a->GetName());
                }
                return reason + " ID was reused";
            }
            if (!from.recipes.contains(key)) return label(key, saved.names[i].c_str()) + " was deleted";
            changes.create.push_back(key);
        }
        for (size_t i = 0; i < live.ids.size(); ++i) {
            CK_ID key = live.ids[i];
            if (!present[key]) continue;
            if (!current.contains(key))
                return label(key, live.names[i].c_str()) + " was created after Save";
            changes.destroy.push_back(key);
        }
    }
    for (auto& [key, recipe] : from.recipes) {
        if (!world.ck.GetObject(key)) continue;
        auto it = current.find(key);
        if (it == current.end() || it->second.array != recipe.array || it->second.type != recipe.type ||
            it->second.name != recipe.name)
            return label(key, recipe.name.c_str()) + " changed its owner, type or name";
    }
    return {};
}

void put_objects(World& world, const Objects& from, const Changes& changes) {
    auto& ck = world.ck;
    auto& om = *ck.m_ObjectManager;
    if (!changes.destroy.empty() || !changes.create.empty()) {
        for (CK_ID key : changes.destroy) {
            if (om.DeleteObjects(&key, 1, 0, CK_DESTROY_TEMPOBJECT) != CK_OK || ck.GetObject(key))
                throw std::runtime_error("could not destroy " + label(key, nullptr));
            world.restored.erase(key);
        }
        // The allocator has already held every target ID in this context.
        // Allocate directly into a vacant slot, with a fresh native lifetime.
        om.m_ObjectCount = from.last;
        om.m_FreeObjectIDs.Resize(0);
        for (CK_ID key : changes.create) {
            auto& recipe = from.recipes.at(key);
            auto name = recipe.name.empty() ? nullptr : recipe.name.c_str();
            om.m_FreeObjectIDs.PushBack(key);
            CKObject* object;
            if (recipe.array) {
                auto* cell = ck.CreateCKParameterOut(name, recipe.type);
                if (cell) cell->SetOwner(ck.GetObject(recipe.array));
                object = cell;
            } else {
                object = ck.CreateObject(CKCID_OBJECT, name, CK_OBJECTCREATION_NONAMECHECK);
            }
            if (id(object) != key) throw std::runtime_error("could not create " + label(key, name));
            auto& list = *from.classes[object->GetClassID()];
            auto offset = std::ranges::find(list.ids, key) - list.ids.begin();
            world.restored[key] = {ck.GetObjectHandle(key).Lifetime, list.lives[offset]};
        }
        world.directory[CKCID_OBJECT].reset();
        world.directory[CKCID_PARAMETEROUT].reset();
    }
    om.m_ObjectCount = from.last;
    for (int c = 1; c < from.classes.size(); ++c)
        if (world.directory[c] != from.classes[c]) {
            assign(om.m_ClassLists[c], from.classes[c]->ids);
            world.directory[c].reset();
        }
    assign(om.m_FreeObjectIDs, from.free);
    assign(om.m_DynamicObjects, from.dynamic);
    size_t i = 0;
    world_objects(ck, from.classes, [&](CKObject& object) {
        auto flags = from.flags[i++];
        // A name can be shared or copied. Only CK owns its storage.
        object.ModifyObjectFlags(flags & ~CK_OBJECT_NAMESHARED, ~flags & ~CK_OBJECT_NAMESHARED);
    });
}

std::string compare_objects(const Objects& a, const Objects& b) {
    if (a.recipes.size() != b.recipes.size()) return "object recipes";
    for (auto& [key, x] : a.recipes) {
        auto it = b.recipes.find(key);
        if (it == b.recipes.end() || it->second.name != x.name || it->second.type != x.type ||
            it->second.array != x.array) return label(key, x.name.c_str()) + " recipe";
    }
    if (a.last != b.last || a.free != b.free || a.dynamic != b.dynamic) return "object allocator";
    if (a.classes.size() != b.classes.size()) return "class count";
    for (int c = 1; c < a.classes.size(); ++c) {
        if (a.classes[c] == b.classes[c]) continue;
        auto& x = *a.classes[c];
        auto& y = *b.classes[c];
        if (x.ids != y.ids || x.names != y.names || x.lives != y.lives)
            return "object list of class " + std::to_string(c);
    }
    return a.flags == b.flags ? "" : "object flags";
}

}  // namespace reck2::snapshot
