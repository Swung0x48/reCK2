#include "world.hpp"
#include "../classes/access.hpp"
#include "RCKRenderContext.h"
#include "RCKRenderManager.h"
#include "RCKRenderObject.h"
#include "RCKMesh.h"

namespace reck2::snapshot {
namespace {

// Code stays loaded for the life of the world. Arguments can move when
// objects or manager-owned buffers are recreated. Resolve them after Load.
void* resolve(CKContext& ck, Argument ref) {
    switch (ref.kind) {
    case Argument::Number: return reinterpret_cast<void*>(uintptr_t(ref.key));
    case Argument::Object: return ck.GetObject(ref.key);
    case Argument::Manager: return ck.GetManager(int(ref.key));
    default: {
        auto* p = CKParameter::Cast(ck.GetObject(ref.key));
        if (!p) return nullptr;
        auto bytes = own::Access::value(*p).bytes();
        if (ref.kind == Argument::Buffer) return const_cast<std::uint8_t*>(bytes.data());  // never one that a snapshot copies by its bytes
        void* target = nullptr;
        if (bytes.size() >= sizeof(target)) std::memcpy(&target, bytes.data(), sizeof(target));
        return target;
    }
    }
}

Argument identify(World& world, void* arg) {
    auto& ck = world.ck;
    auto number = reinterpret_cast<uintptr_t>(arg);
    if (!number || (number < (1u << 24) && ck.GetObject(CK_ID(number))))
        return {Argument::Number, CK_ID(number)};
    auto& cache = world.arguments;
    auto it = cache.find(arg);
    if (it != cache.end() && resolve(ck, it->second) == arg) return it->second;
    for (int i = 0; i < ck.GetManagerCount(); ++i)
        if (ck.GetManager(i) == arg) return cache[arg] = {Argument::Manager, CK_ID(i)};
    for (auto* p : world.indirect) {
        Argument data{Argument::Buffer, p->GetID()};
        if (resolve(ck, data) == arg) return cache[arg] = data;
        Argument target{Argument::Pointee, p->GetID()};
        if (resolve(ck, target) == arg) return cache[arg] = target;
    }
    for (auto& list : world.who->classes)
        for (CK_ID key : list->ids)
            if (ck.GetObject(key) == arg) return cache[arg] = {Argument::Object, key};
    throw std::runtime_error("unowned render callback argument");
}

struct Callbacks {
    World& world;
    Archive& io;
    RCKRenderManager& renderer;

    void entry(VxCallBack& cb) {
        auto fn = io.loading() ? uintptr_t{} : reinterpret_cast<uintptr_t>(cb.callback);
        auto ref = io.loading() ? Argument{} : identify(world, cb.argument);
        io(fn, ref.kind, ref.key, cb.temp);
        if (io.loading()) {
            cb.callback = reinterpret_cast<void*>(fn);
            cb.argument = resolve(world.ck, ref);
            if (ref.kind != Argument::Number && !cb.argument)
                throw std::runtime_error("missing render callback argument");
        }
    }

    void container(CKCallbacksContainer& c) {
        auto list = [&](auto& entries, auto& temporary) {
            int n = io.count(entries.Size());
            if (io.loading()) entries.Resize(n);
            for (int i = 0; i < n; ++i) {
                auto& cb = entries[i];
                entry(cb);
                if (io.loading() && cb.temp) {
                    VxCallBack pending{};
                    pending.callback = &c;
                    pending.argument = cb.callback;
                    pending.arg2 = cb.argument;
                    temporary.PushBack(pending);
                }
            }
        };
        list(c.m_PreCallBacks, renderer.m_TemporaryPreRenderCallbacks);
        list(c.m_PostCallBacks, renderer.m_TemporaryPostRenderCallbacks);
        bool has = c.m_Callback != nullptr;
        io(has);
        if (io.loading() && !has) {
            delete c.m_Callback;
            c.m_Callback = nullptr;
        }
        if (has) {
            if (!c.m_Callback) c.m_Callback = new VxCallBack{};
            entry(*c.m_Callback);
        }
    }

    void optional(CKCallbacksContainer*& c) {
        bool has = c != nullptr;
        io(has);
        if (!has) return;
        if (!c) c = new CKCallbacksContainer;
        container(*c);
    }
};

struct Render : RCKRenderObject {
    static void restore(RCKRenderObject& o, Callbacks& calls) {
        if (calls.io.loading() && o.*&Render::m_Callbacks) o.RemoveAllCallbacks();
        calls.optional(o.*&Render::m_Callbacks);
    }
};

struct Mesh : RCKMesh {
    static void restore(RCKMesh& m, Callbacks& calls) {
        if (calls.io.loading() && (m.*&Mesh::m_RenderCallbacks || m.*&Mesh::m_SubMeshCallbacks))
            m.RemoveAllCallbacks();
        calls.optional(m.*&Mesh::m_RenderCallbacks);
        calls.optional(m.*&Mesh::m_SubMeshCallbacks);
    }
};

}  // namespace

void render_callbacks(World& world, Archive& io) {
    auto& ck = world.ck;
    auto* rm = static_cast<RCKRenderManager*>(ck.GetManagerByGuid(RENDER_MANAGER_GUID));
    if (!rm || !world.needs.picture) return;
    if (io.loading()) {
        rm->m_TemporaryPreRenderCallbacks.Resize(0);
        rm->m_TemporaryPostRenderCallbacks.Resize(0);
    }
    Callbacks calls{world, io, *rm};
    each<RCKRenderContext>(ck, CKCID_RENDERCONTEXT, [&](auto& c) {
        calls.container(c.m_PreRenderCallBacks);
        calls.container(c.m_PostRenderCallBacks);
        calls.container(c.m_PostSpriteRenderCallBacks);
    });
    each<RCKRenderObject>(ck, CKCID_RENDEROBJECT, [&](auto& o) { Render::restore(o, calls); });
    each<RCKMesh>(ck, CKCID_MESH, [&](auto& m) { Mesh::restore(m, calls); });
}

}  // namespace reck2::snapshot
