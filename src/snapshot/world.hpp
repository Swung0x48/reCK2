#pragma once

#include "reck2/CKSnapshotManager.h"
#include "reck2/own/engine_snapshot.hpp"
#include "reck2/own/shared_bytes.hpp"
#include "reck2/state/copies.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <span>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

class RCK3dEntity;
class RCKMesh;

namespace reck2::snapshot {

using Bytes = std::vector<unsigned char>;
using own::SharedBytes;

struct Needs {
    bool picture = true, sound = true, camera = true, random = true;
    bool whole = false;   // for tests: a complete copy with each snapshot (whole.cpp)
};

inline CK_ID id(CKObject* object) { return object ? object->GetID() : 0; }
std::string label(CK_ID id, const char* name);

template<class T, class F>
void each(CKContext& ck, CK_CLASSID type, F visit) {
    // Unlike GetObjectListByType this does not borrow the context's scratch list.
    auto& lists = ck.m_ObjectManager->m_ClassLists;
    for (int c = 1; c < lists.Size(); ++c) {
        if (c != type && !CKIsChildClassOf(c, type)) continue;
        auto& list = lists[c];
        for (int i = 0; i < list.Size(); ++i)
            visit(*static_cast<T*>(ck.GetObject(list[i])));
    }
}

// Internal records never cross an ABI or a process boundary. A single field
// list serves both directions. Only the manager can supply a read buffer.
class Archive {
public:
    // The buffer only grows, so parts that share one seldom allocate.
    explicit Archive(Bytes& buffer) : out_(&buffer) {}
    explicit Archive(const SharedBytes& in) : from_(&in), in_(in.from(0)) {}
    explicit Archive(const Bytes& in) : in_(in) {}
    bool loading() const { return !out_; }
    std::span<const unsigned char> written() const { return {out_->data(), used_}; }

    void bytes(void* data, size_t n) {
        if (!n) return;
        if (out_) std::memcpy(take(n), data, n);
        else std::memcpy(data, read(n), n);
    }

    template<class... T>
    void operator()(T&... fields) {
        static_assert((!std::is_pointer_v<T> && ...));
        constexpr size_t n = (sizeof(T) + ...);
        if (out_) {
            auto* to = take(n);
            ((std::memcpy(to, &fields, sizeof(T)), to += sizeof(T)), ...);
        } else {
            auto* from = read(n);
            ((std::memcpy(&fields, from, sizeof(T)), from += sizeof(T)), ...);
        }
    }

    int count(int n) { (*this)(n); return n; }

    template<class T>
    void object(CKContext& ck, T*& value) {
        CK_ID key = loading() ? 0 : id(value);
        (*this)(key);
        if (loading()) value = static_cast<T*>(ck.GetObject(key));
    }

    template<class List>
    void objects(CKContext& ck, List& list) {
        int n = count(list.Size());
        if (loading()) list.Resize(n);
        for (int i = 0; i < n; ++i) object(ck, list[i]);
    }

    void finish() const {
        if (from_ ? at_ != from_->size() : !in_.empty()) throw std::runtime_error("extra bytes in CK record");
    }

    // The next `n` bytes of the record, in one piece until the next field.
    const unsigned char* read(size_t n) {
        at_ += n;
        if (n < in_.size() || (!from_ && n == in_.size())) {
            auto* from = in_.data();
            in_ = in_.subspan(n);
            return from;
        }
        if (!from_ || at_ > from_->size()) throw std::runtime_error("short CK record");
        joined_.resize(n);
        from_->read(at_ - n, joined_.data(), n);
        in_ = from_->from(at_);
        return joined_.data();
    }

    // Room for `n` bytes, until the next field.
    unsigned char* take(size_t n) {
        if (n > out_->size() - used_) out_->resize((std::max)(2 * out_->size(), used_ + n));
        used_ += n;
        return out_->data() + used_ - n;
    }

private:
    Bytes* out_ = nullptr;
    size_t used_ = 0;
    const SharedBytes* from_ = nullptr;   // null: all of it is in in_
    size_t at_ = 0;
    std::span<const unsigned char> in_;   // what follows, as far as it lies in one piece
    Bytes joined_;                        // a field that does not
};

struct Issue {
    CKObject* object;
    CKBaseManager* manager;
    std::string reason;
};
using Issues = std::vector<Issue>;

struct Section {
    CKGUID guid;
    CKBaseManager* owner;   // null: the host
    CKSnapshotSupport* support;
    SharedBytes bytes;

    const char* name() const {
        if (!owner) return "host";
        const char* own = owner->GetName();
        return own ? own : "manager";
    }
};

// How to make an object again. The world keeps one of each kind, so equal ones are one and the same.
struct Recipe {
    CK_ID key = 0;
    CK_ID array = 0;
    CKGUID type;
    CK_CLASSID cid = CKCID_OBJECT;
    bool named = false;   // an empty name is not the same as none
    std::string name;
    struct Less { bool operator()(const Recipe& a, const Recipe& b) const; };
};

// As the objects were gone through.
struct Recipes {
    std::vector<CK_ID> keys;
    std::vector<const Recipe*> all;
    size_t bytes = 0;   // of what they say
    const Recipe* find(CK_ID key) const;
};

struct ClassList {
    std::vector<CK_ID> ids;
    std::vector<CKQWORD> lives;
    std::vector<const std::string*> names;   // in World::names, for messages: as they were when the object was first seen
};
using Directory = std::vector<std::shared_ptr<const ClassList>>;

// Who the objects are. Snapshots share it until that changes.
struct Identity {
    Directory classes;
    int last = 0;
    bool allocator = false;      // whether these two are of the same time
    SharedBytes free, dynamic;   // lists of IDs
    std::shared_ptr<const Recipes> recipes;
    bool operator==(const Identity&) const = default;
};

struct Objects {
    std::shared_ptr<const Identity> who;
    SharedBytes flags;   // the flag word of each ID, 0 if no object outside the scripts has it
};

struct Changes {
    std::vector<CK_ID> destroy;
    std::vector<CK_ID> create;
};

struct Argument {
    enum Kind : unsigned char { Number, Object, Manager, Pointee };
    Kind kind = Number;
    CK_ID key = 0;
};

// The members of a scene as its table has them, and their order by ID.
struct SceneOrder {
    std::vector<CK_ID> table;
    std::vector<int> sorted;
};

// A record for each entity or mesh. Those that were not written since the last snapshot are shared with it.
using Records = own::SharedList<Bytes>;

// The objects of a class whose writers say so, and what was last taken of them or put back.
template<class T>
struct Written {
    Directory lists;   // the class lists that `all` is of
    std::vector<T*> all;
    std::unordered_map<const T*, CKDWORD> number;   // of each in `all`
    Records records;
    CKDWORD taken = 0;   // the render manager's count of then: another one says that somebody else emptied its list
    bool look_at_all = true;
};

// The flag words as they were last taken or put back.
struct Flags {
    SharedBytes words;
    std::uint64_t taken = 0;   // own::Engine::flags_taken of then, as in Written
    bool look_at_all = true;
};

// The last copy of own::Engine::world.
struct Memory {
    explicit Memory(const state::Heap& heap) : copies(heap, std::make_shared<state::Cells>()) {}
    state::Copies copies;
    std::uint64_t taken = 0;   // own::Engine::world_taken of then, as in Written
    bool look_at_all = true;
};

struct World {
    explicit World(CKContext& context);
    CKContext& ck;
    own::EngineSnapshots scripts;
    Needs needs;
    std::shared_ptr<const Identity> who;   // the last result ...
    struct Counters {
        std::uint64_t objects = 0, edits = 0;
        bool operator==(const Counters&) const = default;
    } counted;                             // ... and the counters it is good for
    std::uint64_t altered_taken = 0;       // own::Engine::altered_taken of then
    bool supported = false;                // it has no object of a class that is not supported
    std::unordered_set<std::string> names;
    std::set<Recipe, Recipe::Less> recipes;
    struct Restored { CKQWORD native, original; };
    std::map<CK_ID, Restored> restored;
    std::map<CK_ID, std::vector<Bytes>> geometry;   // the large arrays of each mesh, as the first snapshot found them
    std::map<std::pair<CK_ID, CK_ID>, Bytes> channel_uvs;   // by mesh and material: channels come and go
    std::span<CKParameter* const> indirect;
    std::vector<CKParameter*> in_heap;   // those of them whose value CK keeps in a place of its own
    enum class Keeper : unsigned char { Nobody, Heap, Manager };
    std::vector<CKParameter*> asked;   // the indirect parameters ...
    std::vector<Keeper> keepers;       // ... who keeps the value of each ...
    CKQWORD asked_at = 0;              // ... and the version of the scripts at which that was found
    std::unordered_map<void*, Argument> arguments;
    std::span<const Section> managers;
    // The last results. Each is compared with the world before it serves again.
    // A snapshot shares with them what is the same, and a restore makes them those of its snapshot.
    std::vector<std::shared_ptr<const SharedBytes>> parts;
    using Key = std::array<CKQWORD, 2>;
    std::vector<Key> keys;               // Part::key of each of them when it was taken
    std::vector<SharedBytes> sections;   // of the supports
    std::vector<CKQWORD> versions;       // CKSnapshotSupport::GetStateVersion of each when its section was that
    Flags flags;
    Memory memory;
    std::map<CK_ID, SceneOrder> scenes;
    Written<RCK3dEntity> entities;
    Written<RCKMesh> meshes;
    Bytes buffer;   // for one Archive at a time
    std::vector<CK_ID> now, want;   // of one mesh at a time
};

struct Part {
    const char* name;
    void (*transfer)(World&, Archive&);
    // Counters: the part is as it was as long as they are. Null, or all zero: it is looked at every time.
    World::Key (*key)(World&) = nullptr;
};

// One object or manager of a complete copy (whole.cpp).
struct WholeObject {
    CK_ID id;
    CK_CLASSID cid;
    std::string name;
    Bytes bytes = {};
    using Member = std::pair<size_t, const char*>;   // from this byte on they are this member's
    std::vector<Member> members = {};
};
using Whole = std::vector<WholeObject>;

struct Image {
    own::EngineSnapshot scripts;
    Objects objects;
    Records entities, meshes;
    state::Copy memory;
    std::vector<std::shared_ptr<const SharedBytes>> parts;
    std::vector<Section> managers;
    std::shared_ptr<const Whole> whole;   // null: not asked for
    CKQWORD size() const;
};

// The next take or restore goes by no mark.
void look_at_all(World& world);
void capture(World& world, Image& into);
std::string check(World& world, const Image& from, Changes& changes);
void restore(World& world, const Image& from, const Changes& changes);
// For tests: the part that is another one although its counters are not; empty: none.
std::string unannounced(World& world);
std::string unannounced_objects(World& world);
// `exact`: a support's section by its bytes alone, without asking it.
std::string compare(World& world, const Image& a, const Image& b, bool lives, bool exact);
std::shared_ptr<const Whole> take_whole(World& world);
// The first difference by object and member; empty: none.
std::string compare_whole(const Whole& a, const Whole& b);

void take_objects(World& world, Objects& into);
std::string check_objects(World& world, const Objects& from, Changes& changes);
void put_flags(World& world, const Objects& from);
void clear_cells(CKDataArray& table, const std::vector<CK_ID>& ids);
void put_objects(World& world, const Objects& from, const Changes& changes);
void take_flags(World& world, SharedBytes& into);
std::string compare_objects(const Objects& a, const Objects& b, bool lives);

// What lies in the world's memory: calls f(whose it is in words, where, how many bytes, what it means there), by kind.
using EachStored = std::function<void(const std::string& whose, const void* at, size_t bytes, std::string_view value)>;
void scene_flags(World& world, const EachStored& f);
// After the world's memory was put back: objects that were made, and members if any joined a scene, ask where theirs lies.
void find_places(World& world, const std::vector<CK_ID>& made, bool joined);
void array_cells(World& world, const EachStored& f);
void object_states(World& world, const EachStored& f);
// The same for the objects of another time, when the memory is that time's.
void object_states(World& world, const Identity& who, const EachStored& f);
void take_memory(World& world, state::Copy& into);
void put_memory(World& world, const state::Copy& from);
// By what lies there, if they differ in any byte. They are put into the world for it, one after the other.
std::string compare_memory(World& world, const Image& a, const Image& b);
// For tests: what was written without a mark since the last take or put; empty: nothing.
std::string unmarked_memory(World& world);

// The first record that differs, of the objects below a class.
std::string compare_records(const Image& a, const Image& b, Records Image::*of, CK_CLASSID base);

// Calls f(number) for each object of the class that can differ from its last record. `listed` has those that say so, since
// somebody emptied it, and `taken` how often that was; null: there is no render manager.
template<class T, class F>
void each_written(World& world, Written<T>& last, CK_CLASSID base, XArray<T*>* listed, CKDWORD* taken, F f) {
    Directory lists;
    for (int c = 1; c < world.who->classes.size(); ++c)
        if (c == base || CKIsChildClassOf(c, base)) lists.push_back(world.who->classes[c]);
    bool all = !listed || *taken != last.taken || last.look_at_all;
    if (lists != last.lists) {
        all = true;
        last.lists = std::move(lists);
        last.all.clear();
        last.number.clear();
        each<T>(world.ck, base, [&](T& object) {
            last.number.emplace(&object, static_cast<CKDWORD>(last.all.size()));
            last.all.push_back(&object);
        });
        last.records.shorten(last.all.size());
    }
    if (all)
        for (CKDWORD i = 0; i < last.all.size(); ++i) f(i);
    else
        for (auto* object : *listed) f(last.number.at(object));
    last.look_at_all = false;
    if (!listed) return;
    for (auto* object : *listed) object->m_Written = FALSE;
    listed->Resize(0);
    last.taken = ++*taken;
}

void save_support(World& world, std::vector<Section>& sections, Issues& issues);
// Passes over those whose state is that of the section by their own word. `own_only`: whether each Load left alone what is
// not its support's.
std::string read_support(const World& world, const std::vector<Section>& sections, bool apply, bool* own_only = nullptr);
// After a load: the sections are the state of their supports.
void have_support(World& world, const std::vector<Section>& sections);
// For tests: the support that would write other bytes although its number is the same; empty: none.
std::string unannounced_support(World& world);
bool same_support(const World& world, const Section& a, const Section& b);
void unsupported_objects(World& world, Issues& issues);
void temporary_parameters(CKContext& ck, Issues& issues);
void parameters(World& world, Issues& issues, const own::EngineSnapshot* saved);
void heap(World& world, Archive& io);
void indirect(World& world, Archive& io);
World::Key indirect_key(World& world);
void dependencies(World& world, Archive& io);
void cell_parameters(World& world, Archive& io);
World::Key cell_parameters_key(World& world);
void columns(World& world, Archive& io);
World::Key columns_key(World& world);
void groups(World& world, Archive& io);
World::Key groups_key(World& world);
void attributes(World& world, Archive& io);
World::Key attributes_key(World& world);
void scene_layout(World& world, Archive& io);
World::Key scene_layout_key(World& world);
void scene_settings(World& world, Archive& io);
void scenes(World& world, Archive& io);
World::Key scenes_key(World& world);
void time(World& world, Archive& io);
void message_layout(World& world, Archive& io);
World::Key message_layout_key(World& world);
void messages(World& world, Archive& io);
void waves(World& world, Archive& io);
void take_entities(World& world, Records& into);
void put_entities(World& world, const Records& from);
void scene_graph(World& world, Archive& io);
void motion(World& world, Archive& io);
void screens(World& world, Archive& io);
World::Key screens_key(World& world);
void cameras(World& world, Archive& io);
void lights(World& world, Archive& io);
void materials(World& world, Archive& io);
void textures(World& world, Archive& io);
void mesh_layout(World& world, Archive& io);
World::Key mesh_layout_key(World& world);
void take_meshes(World& world, Records& into);
void put_meshes(World& world, const Records& from);
void render_callbacks(World& world, Archive& io);
void render_layout(World& world, Archive& io);
World::Key render_layout_key(World& world);
void render_bindings(World& world, Archive& io);

}  // namespace reck2::snapshot
