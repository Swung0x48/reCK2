#include "world.hpp"
#include "../classes/access.hpp"

#include <array>
#include <bitset>
#include <tuple>

namespace reck2::snapshot {

std::string label(CK_ID key, const char* name) {
    return (name && *name ? std::string(name) : "object") + " #" + std::to_string(key);
}

bool Recipe::Less::operator()(const Recipe& a, const Recipe& b) const {
    const auto all = [](const Recipe& r) { return std::tie(r.key, r.array, r.type.d1, r.type.d2, r.cid, r.named, r.name); };
    return all(a) < all(b);
}

const Recipe* Recipes::find(CK_ID key) const {
    const auto at = std::ranges::find(keys, key);
    return at != keys.end() ? all[at - keys.begin()] : nullptr;
}

namespace {

// `last` stays as it is where it is what `now` lists.
void share(SharedBytes& last, XObjectArray& now) {
    last = SharedBytes({reinterpret_cast<const unsigned char*>(now.Begin()), now.Size() * sizeof(CK_ID)}, last);
}

void assign(XObjectArray& list, const SharedBytes& ids) {
    list.Resize(static_cast<int>(ids.size() / sizeof(CK_ID)));
    ids.read(0, list.Begin(), ids.size());
}
void assign(XObjectArray& list, const std::vector<CK_ID>& ids) {
    list.Resize(static_cast<int>(ids.size()));
    std::ranges::copy(ids, list.Begin());
}

CKQWORD lifetime(const World& world, CK_ID key) {
    auto native = world.ck.GetObjectHandle(key).Lifetime;
    auto it = world.restored.find(key);
    return it != world.restored.end() && it->second.native == native ? it->second.original : native;
}

// How many entries both lists begin with.
size_t same_start(const ClassList& a, const ClassList& b) {
    const auto ids = std::ranges::mismatch(a.ids, b.ids).in1 - a.ids.begin();
    return std::mismatch(a.lives.begin(), a.lives.begin() + ids, b.lives.begin()).first - a.lives.begin();
}

// CK appends a registration and compacts a deletion without reordering
// survivors. Even a replacement with the same ID changes the tail lifetime.
// Rebuild only changed classes, from the first entry that is another one.
void class_lists(World& world, Directory& classes) {
    auto& ck = world.ck;
    auto& lists = ck.m_ObjectManager->m_ClassLists;
    classes.resize(lists.Size());
    for (int c = 0; c < lists.Size(); ++c) {
        auto& list = lists[c];
        auto& previous = classes[c];
        const size_t n = list.Size();
        if (previous && n == previous->ids.size() && (!n || lifetime(world, list.Back()) == previous->lives.back()))
            continue;

        auto now = std::make_shared<ClassList>();
        if (n) now->ids.assign(list.Begin(), list.End());
        now->lives.reserve(n);
        now->names.reserve(n);
        if (previous) {
            size_t same = std::ranges::mismatch(now->ids, previous->ids).in1 - now->ids.begin();
            while (same && lifetime(world, now->ids[same - 1]) != previous->lives[same - 1]) --same;   // one that came last
            now->lives.assign(previous->lives.begin(), previous->lives.begin() + same);
            now->names.assign(previous->names.begin(), previous->names.begin() + same);
        }
        for (size_t i = now->lives.size(); i < n; ++i) {
            const CK_ID key = now->ids[i];
            auto* object = ck.GetObject(key);
            if (!object || object->GetClassID() != c) throw std::runtime_error("inconsistent CK class list");
            now->lives.push_back(lifetime(world, key));
            auto name = object->GetName();
            if (!name || !*name) name = CKClassIDToString(c);
            now->names.push_back(&*world.names.emplace(name ? name : "").first);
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

constexpr size_t InGrain = SharedBytes::Grain / sizeof(CKDWORD);   // flag words in a part that snapshots share
using Words = std::array<CKDWORD, InGrain>;

// Calls f(grain, bits) for the grains of `count` IDs with one whose word was written since the last snapshot, or that
// went to another object; a bit says which. Those from the grain `had` on are new. None counts as written from then on.
template<class F>
void each_written(World& world, size_t count, size_t had, F f) {
    auto& engine = own::Access::engine(&world.ck);
    auto& last = world.flags;
    const bool all = last.look_at_all || last.taken != engine.flags_taken;
    std::bitset<InGrain> bits;
    for (size_t g = 0; g * InGrain < count; ++g) {
        if (all || g >= had) {
            bits.set();
        } else {
            constexpr size_t Words64 = InGrain / 64;
            const auto& written = engine.flags_written.words;
            bits.reset();
            for (size_t w = 0; w < Words64 && g * Words64 + w < written.size(); ++w)
                if (const auto word = written[g * Words64 + w]) bits |= std::bitset<InGrain>(word) << 64 * w;
        }
        if (bits.any()) f(g, bits);
    }
    engine.flags_written.clear();
    last.taken = ++engine.flags_taken;
    last.look_at_all = false;
}

// The object whose flag word is in a snapshot, if there is one.
CKObject* flagged(const World& world, size_t key) {
    auto* object = world.ck.GetObject(static_cast<CK_ID>(key));
    return object && !script(object->GetClassID()) ? object : nullptr;
}

// A table owns its ordinary parameter cells. A shortcut, a parameter
// with destinations or an indirect value needs more than this recipe.
// `stands`, asked for the ID and the array: whether the last recipe for it still holds. Then it has been taken.
template<class Stands, class F>
void each_recipe(CKContext& ck, Stands stands, F visit) {
    const bool app_data = ck.m_ObjectManager->m_ObjectAppData.Size() != 0;
    // Only classes whose complete mutable state is in the world records
    // can be made from class and name. Keep resource identities strict.
    for (auto cid : {CKCID_OBJECT, CKCID_BEOBJECT, CKCID_GROUP, CKCID_MATERIAL, CKCID_2DENTITY}) {
        auto& list = ck.m_ObjectManager->m_ClassLists[cid];
        for (int i = 0; i < list.Size(); ++i) {
            if (stands(list[i], 0)) continue;
            auto* o = ck.GetObject(list[i]);
            if (app_data && o->GetAppData()) continue;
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
                auto* p = reinterpret_cast<CKParameterOut*>(*std::as_const(a).GetElement(r, c));
                if (p && stands(p->GetID(), a.GetID())) continue;
                if (!p || p->GetClassID() != CKCID_PARAMETEROUT || p->GetOwner() != &a ||
                    p->GetGUID() != g || p->GetDestinationCount() || (app_data && p->GetAppData()) ||
                    own::Access::value(*p).kind() == own::ValueKind::Address ||
                    (g != CKPGUID_STRING && p->GetDataSize() != type->DefaultSize)) continue;
                visit(p->GetID(), p->GetName(), a.GetID(), g, CKCID_PARAMETEROUT);
            }
        }
    });
}

// The last ones serve again as far as the walk finds them in much the same order. Of an object that nobody altered since,
// its ID is enough.
std::shared_ptr<const Recipes> recipes(World& world, const std::shared_ptr<const Recipes>& last) {
    auto now = std::make_shared<Recipes>();
    const auto add = [&](const Recipe* r) {
        now->keys.push_back(r->key);
        now->all.push_back(r);
        now->bytes += sizeof(r->key) + sizeof(r->array) + sizeof(r->type) + sizeof(r->cid) + r->name.size();
    };
    size_t next = 0;
    const auto again = [&](CK_ID key, auto is) {
        for (size_t i = next; last && i < (std::min)(next + 16, last->all.size()); ++i)
            if (last->keys[i] == key && is(*last->all[i])) {
                next = i + 1;
                add(last->all[i]);
                return true;
            }
        return false;
    };
    auto& engine = own::Access::engine(&world.ck);
    const bool known = last && world.altered_taken == engine.altered_taken && world.counted.edits == world.scripts.version();
    each_recipe(world.ck, [&](CK_ID key, CK_ID array) {
        return known && !engine.objects_altered.has(key) && again(key, [&](const Recipe& r) { return r.array == array; });
    }, [&](CK_ID key, const char* name, CK_ID array, CKGUID type, CK_CLASSID cid) {
        const bool named = name != nullptr;
        if (!named) name = "";
        if (!again(key, [&](const Recipe& r) {
                return r.array == array && r.type == type && r.cid == cid && r.named == named && r.name == name;
            }))
            add(&*world.recipes.insert({key, array, type, cid, named, name}).first);
    });
    engine.objects_altered.clear();
    world.altered_taken = ++engine.altered_taken;
    if (last && last->all == now->all) return last;
    return now;
}

World::Counters counters(World& world) {
    return {own::Access::engine(&world.ck).objects_changed, world.scripts.version()};
}

// Who the objects are. Whatever decides it says so when it changes (CKObjectsChanged, or an edit of a script).
// `allocator`: with the two lists that a snapshot keeps and nobody else asks for.
const std::shared_ptr<const Identity>& identity(World& world, bool allocator) {
    const auto now = counters(world);
    if (world.who && world.counted == now && (world.who->allocator || !allocator)) return world.who;
    auto& om = *world.ck.m_ObjectManager;
    auto who = world.who ? *world.who : Identity{};
    class_lists(world, who.classes);
    who.last = om.m_ObjectCount;
    who.allocator = allocator;
    if (allocator) {
        share(who.free, om.m_FreeObjectIDs);
        share(who.dynamic, om.m_DynamicObjects);
    }
    who.recipes = recipes(world, who.recipes);
    world.counted = now;
    if (!world.who || who != *world.who) world.who = std::make_shared<const Identity>(std::move(who));
    return world.who;
}

}  // namespace

std::string unannounced_objects(World& world) {
    if (!world.who || world.counted != counters(world)) return {};
    auto classes = world.who->classes;
    class_lists(world, classes);
    auto now = recipes(world, nullptr)->all, then = world.who->recipes->all;
    std::ranges::sort(now), std::ranges::sort(then);   // a row that moved changes the order alone
    const bool same = classes == world.who->classes && now == then;
    return same ? std::string() : "an object came, went or got another name, and nobody said so";
}

void unsupported_objects(World& world, Issues& issues) {
    if (world.who && world.counted == counters(world) && world.supported) return;
    const auto before = issues.size();
    auto& ck = world.ck;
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
    world.supported = issues.size() == before;
}

void take_objects(World& world, Objects& into) {
    into.who = identity(world, true);
    take_flags(world, into.flags);
}

void take_flags(World& world, SharedBytes& into) {
    auto& last = world.flags.words;
    const size_t count = world.ck.m_ObjectManager->m_ObjectCount + 1, had = last.size() / SharedBytes::Grain;
    last.resize((count + InGrain - 1) / InGrain * SharedBytes::Grain);
    each_written(world, count, had, [&](size_t g, const auto& bits) {
        Words words{};
        if (g < had) last.read(g * SharedBytes::Grain, words.data(), sizeof(words));
        for (size_t i = 0; i < InGrain; ++i) {
            if (!bits[i]) continue;
            auto* object = flagged(world, g * InGrain + i);
            words[i] = object ? object->GetObjectFlags() & ~CK_OBJECT_NAMESHARED : 0;
        }
        last.put(g, words.data());
    });
    into = last;
}

// The first recipe that the other list does not have, apart from those of `known`. Both are in much the same order.
static const Recipe* only_in(const std::vector<const Recipe*>& list, const std::vector<const Recipe*>& other,
                             const std::vector<CK_ID>& known) {
    size_t next = 0;
    for (auto* recipe : list) {
        if (next < other.size() && other[next] == recipe) {
            ++next;
            continue;
        }
        if (std::ranges::find(known, recipe->key) != known.end()) continue;
        const auto at = std::ranges::find(other, recipe);
        if (at == other.end()) return recipe;
        next = at - other.begin() + 1;
    }
    return nullptr;
}

std::string check_objects(World& world, const Objects& from, Changes& changes) {
    const auto now = identity(world, false);
    if (now == from.who) return {};
    if (now->classes.size() != from.who->classes.size()) return "registered classes changed";
    for (int c = 1; c < now->classes.size(); ++c) {
        if (now->classes[c] == from.who->classes[c]) continue;
        auto& saved = *from.who->classes[c];
        auto& live = *now->classes[c];
        // The saved ones that live come in the order of `live`; what lies between them was born.
        std::vector<size_t> born;
        size_t k = same_start(saved, live);
        for (size_t i = k; i < saved.ids.size(); ++i) {
            const CK_ID key = saved.ids[i];
            if (lifetime(world, key) == saved.lives[i]) {
                while (k < live.ids.size() && live.ids[k] != key) born.push_back(k++);
                if (k++ == live.ids.size()) return "the order of class " + std::to_string(c) + " changed";
                continue;
            }
            // The incoming and outgoing lives are planned independently.
            // Require a recipe on both sides of a reused number.
            const char* name = saved.names[i]->c_str();
            if (world.ck.GetObject(key) && (!now->recipes->find(key) || !from.who->recipes->find(key)))
                return label(key, name) + " ID was reused by an unsupported object";
            if (!from.who->recipes->find(key)) return label(key, name) + " was deleted";
            changes.create.push_back(key);
        }
        while (k < live.ids.size()) born.push_back(k++);
        for (size_t i : born) {
            if (!now->recipes->find(live.ids[i])) return label(live.ids[i], live.names[i]->c_str()) + " was created after Save";
            changes.destroy.push_back(live.ids[i]);
        }
    }
    if (now->recipes == from.who->recipes) return {};
    // Who lives on has the same recipe then and now, or has none both times.
    auto& saved = from.who->recipes->all;
    auto& live = now->recipes->all;
    auto* other = only_in(saved, live, changes.create);
    if (!other) other = only_in(live, saved, changes.destroy);
    return other ? label(other->key, other->name.c_str()) + " changed its owner, type or name" : std::string();
}

void put_objects(World& world, const Objects& from, const Changes& changes) {
    auto& who = *from.who;
    if (world.who == from.who) return;
    auto& ck = world.ck;
    auto& om = *ck.m_ObjectManager;
    if (!changes.destroy.empty()) {
        std::set<CK_ID> tables;
        for (CK_ID key : changes.destroy) tables.insert(world.who->recipes->find(key)->array);
        tables.erase(0);
        for (CK_ID table : tables) clear_cells(*static_cast<CKDataArray*>(ck.GetObject(table)), changes.destroy);
        // Going through the world for whoever refers to an object takes long. For a table's cell there is nobody:
        // a source or destination is an edit of a script, and every ID kept as a value is put back after this.
        auto ids = changes.destroy;
        const auto others = std::ranges::partition(ids, [&](CK_ID key) { return world.who->recipes->find(key)->array != 0; });
        const int cells = static_cast<int>(others.begin() - ids.begin());
        for (CK_ID key : ids) world.restored.erase(key);
        if (!others.empty() && om.DeleteObjects(others.data(), static_cast<int>(others.size()), 0, CK_DESTROY_FREEID) != CK_OK)
            throw std::runtime_error("CK could not remove the outgoing objects");
        om.m_DynamicObjects.Resize(0);   // CK would look for the cells in it, and it is filled below
        if (cells && om.DeleteObjects(ids.data(), cells, 0, CK_DESTROY_FREEID | CK_DESTROY_NONOTIFY) != CK_OK)
            throw std::runtime_error("CK could not remove the outgoing cells");
        for (CK_ID key : ids)
            if (ck.GetObject(key)) throw std::runtime_error("could not destroy " + label(key, nullptr));
    }
    // The allocator has already held every target ID in this context.
    // Allocate directly into a vacant slot, with a fresh native lifetime.
    om.m_ObjectCount = who.last;
    om.m_FreeObjectIDs.Resize(0);
    for (CK_ID key : changes.create) {
        auto& recipe = *who.recipes->find(key);
        auto name = recipe.named ? recipe.name.c_str() : nullptr;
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
        auto& list = *who.classes[recipe.cid];
        auto offset = std::ranges::find(list.ids, key) - list.ids.begin();
        world.restored[key] = {ck.GetObjectHandle(key).Lifetime, list.lives[offset]};
    }
    om.m_ObjectCount = who.last;
    for (int c = 1; c < who.classes.size(); ++c)
        if (world.who->classes[c] != who.classes[c]) assign(om.m_ClassLists[c], who.classes[c]->ids);
    assign(om.m_FreeObjectIDs, who.free);
    assign(om.m_DynamicObjects, who.dynamic);
    world.who = from.who;
    world.counted = counters(world);
}

void put_flags(World& world, const Objects& from) {
    const auto put = [&](size_t g, const auto& bits) {
        Words words;
        from.flags.read(g * SharedBytes::Grain, words.data(), sizeof(words));
        for (size_t i = 0; i < InGrain; ++i) {
            auto* object = bits[i] ? flagged(world, g * InGrain + i) : nullptr;
            // A name can be shared or copied. Only CK owns its storage.
            if (object && (object->GetObjectFlags() ^ words[i]) & ~CK_OBJECT_NAMESHARED)
                object->ModifyObjectFlags(words[i] & ~CK_OBJECT_NAMESHARED, ~words[i] & ~CK_OBJECT_NAMESHARED);
        }
    };
    auto& last = world.flags.words;
    last.each_other(from.flags, [&](size_t g) { put(g, std::bitset<InGrain>().set()); });
    each_written(world, from.flags.size() / sizeof(CKDWORD), last.size() / SharedBytes::Grain, put);
    last = from.flags;
}

std::string compare_objects(const Objects& a, const Objects& b, bool lives) {
    auto &x = *a.who, &y = *b.who;
    if (a.who != b.who) {
        auto p = x.recipes->all, q = y.recipes->all;   // the rows of a table can have moved since
        std::ranges::sort(p);
        std::ranges::sort(q);
        if (p != q) return "object recipes";
        if (x.last != y.last || !(x.free == y.free) || !(x.dynamic == y.dynamic)) return "object allocator";
        if (x.classes.size() != y.classes.size()) return "class count";
        for (int c = 1; c < x.classes.size(); ++c) {
            if (x.classes[c] == y.classes[c]) continue;
            auto &p = *x.classes[c], &q = *y.classes[c];
            if (p.ids != q.ids) return "object list of class " + std::to_string(c);
            for (size_t i = 0; i < p.ids.size(); ++i)
                if (lives && p.lives[i] != q.lives[i]) return label(p.ids[i], p.names[i]->c_str()) + " changed lifetime";
        }
    }
    if (a.flags == b.flags) return {};
    const auto p = a.flags.flat(), q = b.flags.flat();
    const auto key = (std::ranges::mismatch(p, q).in1 - p.begin()) / sizeof(CKDWORD);
    return label(static_cast<CK_ID>(key), nullptr) + " flags";
}

}  // namespace reck2::snapshot
