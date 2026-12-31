#pragma once

#include "reck2/CKSnapshotManager.h"
#include "reck2/own/engine_snapshot.hpp"

#include <algorithm>
#include <cstring>
#include <map>
#include <span>
#include <stdexcept>
#include <unordered_map>

namespace reck2::snapshot {

using Bytes = std::vector<unsigned char>;

struct Needs {
    bool picture = true, sound = true, camera = true, random = true;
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
    explicit Archive(Bytes& out) : out_(&out) {}
    explicit Archive(const Bytes& in) : in_(in) {}
    bool loading() const { return !out_; }

    void bytes(void* data, size_t n) {
        if (!n) return;
        if (out_) {
            auto* first = static_cast<unsigned char*>(data);
            out_->insert(out_->end(), first, first + n);
        } else {
            if (n > in_.size()) throw std::runtime_error("short CK record");
            std::memcpy(data, in_.data(), n);
            in_ = in_.subspan(n);
        }
    }

    template<class... T>
    void operator()(T&... fields) {
        static_assert((!std::is_pointer_v<T> && ...));
        (bytes(&fields, sizeof(fields)), ...);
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
        if (!in_.empty()) throw std::runtime_error("extra bytes in CK record");
    }

private:
    Bytes* out_ = nullptr;
    std::span<const unsigned char> in_;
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
    Bytes bytes;

    const char* name() const {
        if (!owner) return "host";
        const char* own = owner->GetName();
        return own ? own : "manager";
    }
};

struct Recipe {
    std::string name;
    CK_ID array = 0;
    CKGUID type;
    CK_CLASSID cid = CKCID_OBJECT;
};

struct ClassList {
    std::vector<CK_ID> ids;
    std::vector<CKQWORD> lives;
    std::vector<std::string> names;
};
using Directory = std::vector<std::shared_ptr<const ClassList>>;

struct Objects {
    Directory classes;
    int last = 0;
    std::vector<CK_ID> free, dynamic;
    std::vector<CKDWORD> flags;
    std::map<CK_ID, Recipe> recipes;
};

struct Changes {
    std::vector<CK_ID> destroy;
    std::vector<CK_ID> create;
};

struct Argument {
    enum Kind : unsigned char { Number, Object, Manager, Buffer, Pointee };
    Kind kind = Number;
    CK_ID key = 0;
};

struct World {
    explicit World(CKContext& context) : ck(context), scripts(context) {}
    CKContext& ck;
    own::EngineSnapshots scripts;
    Needs needs;
    Directory directory;
    struct Restored { CKQWORD native, original; };
    std::map<CK_ID, Restored> restored;
    std::vector<Bytes> geometry;
    std::map<std::pair<CK_ID, CK_ID>, Bytes> channel_uvs;   // by mesh and material: channels come and go
    std::vector<CKParameter*> indirect;
    std::unordered_map<void*, Argument> arguments;
    std::span<const Section> managers;
};

struct Part {
    const char* name;
    void (*transfer)(World&, Archive&);
};

struct Image {
    own::EngineSnapshot scripts;
    Objects objects;
    std::vector<Bytes> parts;
    std::vector<Section> managers;
    CKQWORD size() const;
};

void capture(World& world, Image& into);
std::string check(World& world, const Image& from, Changes& changes);
void restore(World& world, const Image& from, const Changes& changes);
std::string compare(World& world, const Image& a, const Image& b, bool lives = true);

void take_objects(World& world, Objects& into);
std::string check_objects(World& world, const Objects& from, Changes& changes);
void put_flags(CKContext& ck, const Objects& from);
void clear_cells(CKContext& ck, const std::vector<CK_ID>& ids);
void put_objects(World& world, const Objects& from, const Changes& changes);
std::string compare_objects(const Objects& a, const Objects& b, bool lives);

void save_support(std::vector<Section>& sections, Issues& issues);
std::string read_support(const std::vector<Section>& sections, bool apply);
void unsupported_objects(CKContext& ck, Issues& issues);
void temporary_parameters(CKContext& ck, Issues& issues);
void parameters(World& world, Issues& issues, const own::EngineSnapshot* saved);
void heap(World& world, Archive& io);
void dependencies(World& world, Archive& io);
void arrays(World& world, Archive& io);
void columns(World& world, Archive& io);
void groups(World& world, Archive& io);
void attributes(World& world, Archive& io);
void scene_layout(World& world, Archive& io);
void scenes(World& world, Archive& io);
void time(World& world, Archive& io);
void message_layout(World& world, Archive& io);
void messages(World& world, Archive& io);
void waves(World& world, Archive& io);
void entities(World& world, Archive& io);
void motion(World& world, Archive& io);
void screens(World& world, Archive& io);
void cameras(World& world, Archive& io);
void lights(World& world, Archive& io);
void materials(World& world, Archive& io);
void textures(World& world, Archive& io);
void mesh_layout(World& world, Archive& io);
void meshes(World& world, Archive& io);
void render_callbacks(World& world, Archive& io);
void render_layout(World& world, Archive& io);

}  // namespace reck2::snapshot
