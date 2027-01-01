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

// `last` stays as it is if it is what `now` lists.
template<class T>
void share(std::shared_ptr<const std::vector<T>>& last, std::span<const T> now) {
    if (!last || !std::ranges::equal(*last, now)) last = std::make_shared<const std::vector<T>>(now.begin(), now.end());
}
void share(std::shared_ptr<const std::vector<CK_ID>>& last, XObjectArray& now) {
    share<CK_ID>(last, {now.Begin(), static_cast<size_t>(now.Size())});
}

void assign(XObjectArray& list, const std::vector<CK_ID>& ids) {
    list.Resize(static_cast<int>(ids.size()));
    if (!ids.empty()) std::copy(ids.begin(), ids.end(), list.Begin());
}

CKQWORD lifetime(const World& world, CK_ID key) {
    auto native = world.ck.GetObjectHandle(key).Lifetime;
    auto it = world.restored.find(key);
    return it != world.restored.end() && it->second.native == native ? it->second.original : native;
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
            (!list.Size() || lifetime(world, list.Back()) == previous->lives.back()))
            continue;

        auto now = std::make_shared<ClassList>();
        now->ids = copy(list);
        now->lives.reserve(list.Size());
        now->names.reserve(list.Size());
        size_t old = 0;
        for (auto key : now->ids) {
            if (previous) {
                while (old < previous->ids.size() && previous->ids[old] != key) ++old;
                if (old < previous->ids.size() && previous->lives[old] == lifetime(world, key)) {
                    now->lives.push_back(previous->lives[old]);
                    now->names.push_back(previous->names[old]);
                    continue;
                }
            }
            auto* object = ck.GetObject(key);
            if (!object || object->GetClassID() != c) throw std::runtime_error("inconsistent CK class list");
            now->lives.push_back(lifetime(world, key));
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

// An object stays where it is for as long as it lives, and the class lists tell of every other life.
template<class F>
void world_objects(World& world, const Directory& classes, F visit) {
    refresh(world);
    if (world.listed != classes || world.listed != world.directory) {
        world.objects.clear();
        for (int c = 1; c < classes.size(); ++c)
            if (!script(c))
                for (auto key : classes[c]->ids) world.objects.push_back(world.ck.GetObject(key));
        world.listed = classes;
    }
    for (auto* object : world.objects) visit(*object);
}

// A table owns its ordinary parameter cells. A shortcut, a parameter
// with destinations or an indirect value needs more than this recipe.
template<class F>
void each_recipe(CKContext& ck, F visit) {
    // Only classes whose complete mutable state is in the world records
    // can be made from class and name. Keep resource identities strict.
    for (auto cid : {CKCID_OBJECT, CKCID_BEOBJECT, CKCID_GROUP, CKCID_MATERIAL, CKCID_2DENTITY}) {
        auto& list = ck.m_ObjectManager->m_ClassLists[cid];
        for (int i = 0; i < list.Size(); ++i) {
            auto* o = ck.GetObject(list[i]);
            if (o->GetAppData()) continue;
            if (cid != CKCID_OBJECT) {
                auto* b = static_cast<CKBeObject*>(o);
                if (b->GetScriptCount() || b->GetAttributeCount()) continue;
            }
            visit(list[i], o->GetName(), 0, CKGUID(), cid);
        }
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
                    own::Access::value(*p).kind() == own::ValueKind::Address ||
                    (g != CKPGUID_STRING && p->GetDataSize() != type->DefaultSize)) continue;
                visit(p->GetID(), p->GetName(), a.GetID(), g, CKCID_PARAMETEROUT);
            }
        }
    });
}

// Nothing tells of a new name, application data or a table's cell. The last
// recipes serve again only if a walk finds each of them as it was.
const std::shared_ptr<const Recipes>& recipes(World& world) {
    if (world.recipes) {
        auto& walk = world.recipes->walk;
        size_t n = 0;
        bool same = true;
        each_recipe(world.ck, [&](CK_ID key, const char* name, CK_ID array, CKGUID type, CK_CLASSID cid) {
            same = same && n < walk.size() && walk[n]->first == key && walk[n]->second.cid == cid &&
                   walk[n]->second.array == array && walk[n]->second.type == type && walk[n]->second.name == (name ? name : "");
            ++n;
        });
        if (same && n == walk.size()) return world.recipes;
    }
    auto now = std::make_shared<Recipes>();
    each_recipe(world.ck, [&](CK_ID key, const char* name, CK_ID array, CKGUID type, CK_CLASSID cid) {
        now->walk.push_back(&*now->all.emplace(key, Recipe{name ? name : "", array, type, cid}).first);
    });
    return world.recipes = std::move(now);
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
    into.recipes = recipes(world);
    into.last = om.m_ObjectCount;
    share(world.free, om.m_FreeObjectIDs);
    share(world.dynamic, om.m_DynamicObjects);
    world.flags_now.clear();
    world_objects(world, into.classes, [&](CKObject& object) {
        world.flags_now.push_back(object.GetObjectFlags() & ~CK_OBJECT_NAMESHARED);
    });
    share<CKDWORD>(world.flags, world.flags_now);
    into.free = world.free;
    into.dynamic = world.dynamic;
    into.flags = world.flags;
}

std::string check_objects(World& world, const Objects& from, Changes& changes) {
    refresh(world);
    if (world.directory.size() != from.classes.size()) return "registered classes changed";
    const auto now = recipes(world);
    const auto& current = now->all;
    const auto& wanted = from.recipes->all;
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
            // The incoming and outgoing lives are planned independently.
            // Require a recipe on both sides of a reused number.
            if (world.ck.GetObject(key) && (!current.contains(key) || !wanted.contains(key)))
                return label(key, saved.names[i].c_str()) + " ID was reused by an unsupported object";
            if (!wanted.contains(key)) return label(key, saved.names[i].c_str()) + " was deleted";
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
    if (now == from.recipes) return {};
    for (auto& [key, recipe] : wanted) {
        if (!world.ck.GetObject(key) || std::ranges::find(changes.create, key) != changes.create.end()) continue;
        auto it = current.find(key);
        if (it == current.end() || it->second.cid != recipe.cid || it->second.array != recipe.array || it->second.type != recipe.type ||
            it->second.name != recipe.name)
            return label(key, recipe.name.c_str()) + " changed its owner, type or name";
    }
    return {};
}

void put_objects(World& world, const Objects& from, const Changes& changes) {
    auto& ck = world.ck;
    auto& om = *ck.m_ObjectManager;
    if (!changes.destroy.empty() || !changes.create.empty()) {
        world.listed.clear();
        if (!changes.destroy.empty()) {
            clear_cells(ck, changes.destroy);
            // Going through the world for whoever refers to an object takes long. For a table's cell there is nobody:
            // a source or destination is an edit of a script, and every ID kept as a value is put back after this.
            auto ids = changes.destroy;
            const auto others = std::ranges::partition(ids, [&](CK_ID key) { return world.recipes->all.at(key).array != 0; });
            const int cells = static_cast<int>(others.begin() - ids.begin());
            for (CK_ID key : ids) {
                world.directory[ck.GetObject(key)->GetClassID()].reset();
                world.restored.erase(key);
            }
            if ((cells && om.DeleteObjects(ids.data(), cells, 0, CK_DESTROY_FREEID | CK_DESTROY_NONOTIFY) != CK_OK) ||
                (!others.empty() && om.DeleteObjects(others.data(), static_cast<int>(others.size()), 0, CK_DESTROY_FREEID) != CK_OK))
                throw std::runtime_error("CK could not remove the outgoing objects");
            for (CK_ID key : ids)
                if (ck.GetObject(key)) throw std::runtime_error("could not destroy " + label(key, nullptr));
        }
        // The allocator has already held every target ID in this context.
        // Allocate directly into a vacant slot, with a fresh native lifetime.
        om.m_ObjectCount = from.last;
        om.m_FreeObjectIDs.Resize(0);
        for (CK_ID key : changes.create) {
            auto& recipe = from.recipes->all.at(key);
            auto name = recipe.name.empty() ? nullptr : recipe.name.c_str();
            om.m_FreeObjectIDs.PushBack(key);
            CKObject* object;
            if (recipe.array) {
                auto* cell = ck.CreateCKParameterOut(name, recipe.type);
                if (cell) cell->SetOwner(ck.GetObject(recipe.array));
                object = cell;
            } else {
                object = ck.CreateObject(recipe.cid, name, CK_OBJECTCREATION_NONAMECHECK);
            }
            if (id(object) != key) throw std::runtime_error("could not create " + label(key, name));
            world.directory[recipe.cid].reset();
            auto& list = *from.classes[recipe.cid];
            auto offset = std::ranges::find(list.ids, key) - list.ids.begin();
            world.restored[key] = {ck.GetObjectHandle(key).Lifetime, list.lives[offset]};
        }
    }
    om.m_ObjectCount = from.last;
    for (int c = 1; c < from.classes.size(); ++c)
        if (world.directory[c] != from.classes[c]) {
            assign(om.m_ClassLists[c], from.classes[c]->ids);
            world.directory[c] = from.classes[c];
        }
    assign(om.m_FreeObjectIDs, *from.free);
    assign(om.m_DynamicObjects, *from.dynamic);
    world.free = from.free;
    world.dynamic = from.dynamic;
    world.flags = from.flags;
}

void put_flags(World& world, const Objects& from) {
    size_t i = 0;
    world_objects(world, from.classes, [&](CKObject& object) {
        auto flags = (*from.flags)[i++];
        // A name can be shared or copied. Only CK owns its storage.
        if ((object.GetObjectFlags() ^ flags) & ~CK_OBJECT_NAMESHARED)
            object.ModifyObjectFlags(flags & ~CK_OBJECT_NAMESHARED, ~flags & ~CK_OBJECT_NAMESHARED);
    });
}

std::string compare_objects(const Objects& a, const Objects& b, bool lives) {
    auto& others = b.recipes->all;
    if (a.recipes->all.size() != others.size()) return "object recipes";
    for (auto& [key, x] : a.recipes->all) {
        if (a.recipes == b.recipes) break;
        auto it = others.find(key);
        if (it == others.end() || it->second.cid != x.cid || it->second.name != x.name || it->second.type != x.type ||
            it->second.array != x.array) return label(key, x.name.c_str()) + " recipe";
    }
    if (a.last != b.last || *a.free != *b.free || *a.dynamic != *b.dynamic) return "object allocator";
    if (a.classes.size() != b.classes.size()) return "class count";
    for (int c = 1; c < a.classes.size(); ++c) {
        if (a.classes[c] == b.classes[c]) continue;
        auto& x = *a.classes[c];
        auto& y = *b.classes[c];
        if (x.ids != y.ids || x.names != y.names)
            return "object list of class " + std::to_string(c);
        for (size_t i = 0; i < x.ids.size(); ++i)
            if (lives && x.lives[i] != y.lives[i])
                return label(x.ids[i], x.names[i].c_str()) + " changed lifetime";
    }
    return *a.flags == *b.flags ? "" : "object flags";
}

}  // namespace reck2::snapshot
