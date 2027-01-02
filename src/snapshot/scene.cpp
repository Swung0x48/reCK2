#include "world.hpp"
#include "../classes/access.hpp"
#include "VxFPUControlWord.h"

#include <numeric>
#include <ranges>

namespace reck2::snapshot {

namespace {

// Form base-class member pointers in the derived scope. The CK objects
// themselves are always accessed as their real types.
struct Clock : CKTimeManager {
    static void transfer(CKTimeManager& t, Archive& io) {
        // DeltaTimeFree samples the wall clock. A fixed step comes from the host limits.
        io(t.*&Clock::m_MainTickCount, t.*&Clock::m_PlayTime, t.*&Clock::m_DeltaTime,
           t.*&Clock::m_LimitFrameRate, t.*&Clock::m_LimitBehRate, t.*&Clock::m_MaximumDeltaTime,
           t.*&Clock::m_MinimumDeltaTime, t.*&Clock::m_LimitOptions, t.*&Clock::m_LimitFPSDeltaTime,
           t.*&Clock::m_LimitBehDeltaTime, t.*&Clock::m_Paused, t.*&Clock::m_TimeScaleFactor);
    }
};

struct Level : CKLevel {
    static void transfer(CKLevel& l, Archive& io) {
        io(l.*&Level::m_IsReseted, l.*&Level::m_NextActiveScene);
        if (l.*&Level::m_NextActiveScene)
            io(l.*&Level::m_NextSceneActivityFlags, l.*&Level::m_NextSceneResetFlags);
    }
};

struct BeObject : CKBeObject {
    static void find_state(CKBeObject& o, const state::ObjectState& state) {
        (o.*&BeObject::m_Waiting).Bind(CKWorldValue<int>(&state.waiting));
        (o.*&BeObject::m_Priority).Bind(CKWorldValue<int>(&state.priority));
        (o.*&BeObject::m_LastExecutionTime).Bind(CKWorldValue<float>(&state.last_execution_time));
    }
};

struct Scene : CKScene {
    static auto& flags(CKScene& s) { return s.*&Scene::m_SceneObjectFlags; }
    static CKSODHash& table(CKScene& s) { return s.*&Scene::m_SceneObjects; }
    static void camera(CKScene& s, Archive& io) { io(s.*&Scene::m_StartingCamera); }
    static void environment(CKScene& s, Archive& io) {
        io(s.*&Scene::m_EnvironmentSettings, s.*&Scene::m_BackgroundColor, s.*&Scene::m_BackgroundTexture,
           s.*&Scene::m_AmbientLightColor, s.*&Scene::m_FogColor, s.*&Scene::m_FogMode, s.*&Scene::m_FogStart,
           s.*&Scene::m_FogEnd, s.*&Scene::m_FogDensity);
    }
};

}  // namespace

void time(World& world, Archive& io) {
    auto& ck = world.ck;
    auto control = VxGetFPUControlWord();
    io(control);
    if (io.loading()) VxSetFPUControlWord(control);
    Clock::transfer(*ck.GetTimeManager(), io);
    if (world.needs.random) io(ck.m_RandomState);
    io(ck.m_Playing, ck.m_Reseted, ck.m_BehaviorContext.DeltaTime,
       ck.GetBehaviorManager()->m_BehaviorMaxIteration);
}

void groups(World& world, Archive& io) {
    each<CKGroup>(world.ck, CKCID_GROUP, [&](CKGroup& group) {
        const int n = io.count(group.GetObjectCount());
        if (io.loading()) {
            auto saved = io;
            bool same = n == group.GetObjectCount();
            for (int i = 0; i < n && same; ++i) same = saved.count(0) == static_cast<int>(id(group.GetObject(i)));
            if (same) {
                io = saved;
                return;
            }
            group.Clear();
        }
        for (int i = 0; i < n; ++i) {
            CKBeObject* member = io.loading() ? nullptr : group.GetObject(i);
            io.object(world.ck, member);
            if (io.loading() && group.AddObject(member) != CK_OK)
                throw std::runtime_error("group membership");
        }
    });
}

World::Key groups_key(World& world) { return {own::Access::engine(&world.ck).groups_changed + 1}; }

void attributes(World& world, Archive& io) {
    each<CKBeObject>(world.ck, CKCID_BEOBJECT, [&](CKBeObject& object) {
        const int n = object.GetAttributeCount();
        if (!n) return;
        io.count(object.GetID());
        io.count(n);
        for (int i = 0; i < n; ++i) {
            io.count(object.GetAttributeType(i));
            io.count(id(object.GetAttributeParameterByIndex(i)));
        }
    });
    io.count(0);
    auto& manager = *world.ck.GetAttributeManager();
    const int types = io.count(manager.GetAttributeCount());
    for (int t = 0; t < types; ++t) {
        for (auto* list : {&manager.GetAttributeListPtr(t), &manager.GetGlobalAttributeListPtr(t)}) {
            io.count(list->Size());
            for (int i = 0; i < list->Size(); ++i) io.count(id((*list)[i]));
        }
    }
}

World::Key attributes_key(World& world) { return {own::Access::engine(&world.ck).attributes_changed + 1}; }

void scene_layout(World& world, Archive& io) {
    io.count(id(world.ck.GetCurrentScene()));
    each<CKBeObject>(world.ck, CKCID_BEOBJECT, [&](CKBeObject& o) {
        int n = o.GetScriptCount();
        if (!n) return;
        io.count(o.GetID());
        io.count(n);
        for (int i = 0; i < n; ++i) io.count(id(o.GetScript(i)));
    });
}
World::Key scene_layout_key(World& world) {
    return {own::Access::engine(&world.ck).scripts_changed + 1, id(world.ck.GetCurrentScene())};
}

namespace {

using Member = std::pair<CK_ID, CKSceneObjectDesc*>;

// By ID. The table is walked every time, since nothing tells of a new member.
// It is sorted again only if it lists other members or in another order.
std::vector<Member> members(World& world, CKScene& scene) {
    auto& order = world.scenes[scene.GetID()];
    std::vector<Member> table;
    table.reserve(scene.GetObjectCount());
    for (auto it = scene.GetObjectIterator(); !it.End(); it++)
        table.emplace_back(it.GetObjectID(), it.GetObjectDesc());
    if (!std::ranges::equal(table, order.table, {}, &Member::first)) {
        order.table.clear();
        for (auto& member : table) order.table.push_back(member.first);
        order.sorted.resize(table.size());
        std::iota(order.sorted.begin(), order.sorted.end(), 0);
        std::ranges::sort(order.sorted, {}, [&](int i) { return order.table[i]; });
    }
    std::vector<Member> result;
    result.reserve(table.size());
    for (int i : order.sorted) result.push_back(table[i]);
    return result;
}

// A scene that starts goes through its members in the order of the table: by buckets, and in a bucket the last one added
// comes first. So taking members out and putting others in does not give the saved order back.
void table_order(World& world, Archive& io, CKScene& scene) {
    auto& table = Scene::table(scene);
    const auto& live = world.scenes[scene.GetID()].table;
    const int now = table.Index(~CK_ID(0)) + 1;   // buckets: a power of two, and the hash of an ID is the ID
    int buckets = now;
    auto order = live;
    io(buckets);
    order.resize(io.count(static_cast<int>(order.size())));
    io.bytes(order.data(), order.size() * sizeof(CK_ID));
    if (!io.loading() || (buckets == now && order == live)) return;
    CKSODHash again(buckets);
    for (CK_ID key : std::views::reverse(order)) {
        auto* desc = table.FindPtr(key);
        if (!desc) throw std::runtime_error("scene member " + std::to_string(key));
        again.Insert(key, *desc);
    }
    table = std::move(again);
    members(world, scene);
    if (order != live) throw std::runtime_error("order of the scene's members");
}

void initial(World& world, Archive& io, CKSceneObjectDesc& desc) {
    auto*& chunk = desc.m_InitialValue;
    int size = chunk ? chunk->ConvertToBuffer(nullptr) : 0;
    int n = io.count(size);
    if (!n && !size) return;
    if (!io.loading()) {
        chunk->ConvertToBuffer(io.take(n));
        return;
    }
    auto* saved = io.read(n);
    if (n == size) {
        Archive live(world.buffer);
        auto* bytes = live.take(n);
        chunk->ConvertToBuffer(bytes);
        if (!std::memcmp(saved, bytes, n)) return;
    }
    if (chunk) DeleteCKStateChunk(chunk);
    chunk = n ? CreateCKStateChunk(CK_CLASSID(0), nullptr) : nullptr;
    if (n && (!chunk || !chunk->ConvertFromBuffer(const_cast<unsigned char*>(saved))))
        throw std::runtime_error("scene initial value");
}

}  // namespace

void scene_settings(World& world, Archive& io) {
    if (auto* level = world.ck.GetCurrentLevel()) Level::transfer(*level, io);
    if (!world.needs.camera) return;
    each<CKScene>(world.ck, CKCID_SCENE, [&](CKScene& scene) {
        Scene::camera(scene, io);
        if (world.needs.picture) Scene::environment(scene, io);
    });
}

World::Key scenes_key(World& world) {
    CKQWORD members = 0;   // CKSceneObjectIterator::RemoveAt says nothing
    each<CKScene>(world.ck, CKCID_SCENE, [&](CKScene& scene) { members += scene.GetObjectCount(); });
    return {own::Access::engine(&world.ck).scenes_changed + 1, members};
}

// Their flags lie in the world's memory, which is put back after this.
void scenes(World& world, Archive& io) {
    each<CKScene>(world.ck, CKCID_SCENE, [&](CKScene& scene) {
        auto live = members(world, scene);
        bool edited = false;
        int n = io.count(static_cast<int>(live.size()));
        size_t cursor = 0;
        auto remove = [&] {
            auto* o = static_cast<CKSceneObject*>(world.ck.GetObject(live[cursor++].first));
            if (o) scene.RemoveObjectFromScene(o, FALSE);
            edited = true;
        };
        for (int i = 0; i < n; ++i) {
            CK_ID key = io.loading() ? 0 : live[i].first;
            io(key);
            while (cursor < live.size() && live[cursor].first < key) remove();
            CKSceneObjectDesc* desc;
            if (cursor < live.size() && live[cursor].first == key) {
                // An edit moves entries of the scene table.
                desc = edited ? scene.GetSceneObjectDesc(static_cast<CKSceneObject*>(world.ck.GetObject(key)))
                              : live[cursor].second;
                ++cursor;
            } else {
                auto* o = static_cast<CKSceneObject*>(world.ck.GetObject(key));
                scene.AddObjectToScene(o, FALSE);
                edited = true;
                desc = scene.GetSceneObjectDesc(o);
            }
            if (!desc) throw std::runtime_error("scene member " + std::to_string(key));
            initial(world, io, *desc);
        }
        while (cursor < live.size()) remove();
        if (edited) members(world, scene);
        table_order(world, io, scene);
    });
}

void find_places(World& world, const std::vector<CK_ID>& made, bool joined) {
    auto& states = own::Access::engine(&world.ck).object_states;
    for (CK_ID key : made)
        if (auto* o = world.ck.GetObject(key); CKIsChildClassOf(o, CKCID_BEOBJECT))
            BeObject::find_state(*static_cast<CKBeObject*>(o), *states.find(key));
    if (!joined) return;
    each<CKScene>(world.ck, CKCID_SCENE, [&](CKScene& scene) {
        for (auto it = scene.GetObjectIterator(); !it.End(); it++)
            it.GetObjectDesc()->m_Flags.Bind(CKWorldValue<CKDWORD>(Scene::flags(scene).find(it.GetObjectID())));
    });
}

void scene_flags(World& world, const EachStored& f) {
    each<CKScene>(world.ck, CKCID_SCENE, [&](CKScene& scene) {
        Scene::flags(scene).each([&](CK_ID key, const CKDWORD& flags) {
            if (flags)
                f("the flags of #" + std::to_string(key) + " in " + label(scene.GetID(), scene.GetName()), &flags, sizeof(flags),
                  {reinterpret_cast<const char*>(&flags), sizeof(flags)});
        });
    });
}

void waves(World& world, Archive& io) {
    if (!world.needs.sound) return;
    each<CKWaveSound>(world.ck, CKCID_WAVESOUND, [&](CKWaveSound& s) {
        io(s.m_State, s.m_AttachedObject, s.m_OldPosition, s.m_Position, s.m_Direction, s.m_FinalGain,
           s.m_FadeTime, s.m_CurrentTime, s.m_BufferPos, s.m_BufferSize, s.m_DataRead, s.m_DataToRead,
           s.m_DataPlayed, s.m_OldCursorPos, s.m_Duration);
    });
}

}  // namespace reck2::snapshot
