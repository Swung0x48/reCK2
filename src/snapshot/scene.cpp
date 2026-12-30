#include "world.hpp"

namespace reck2::snapshot {

namespace {

// Form base-class member pointers in the derived scope. The CK objects
// themselves are always accessed as their real types.
struct Clock : CKTimeManager {
    static void transfer(CKTimeManager& t, Archive& io) {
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

struct Scene : CKScene {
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
    Clock::transfer(*ck.GetTimeManager(), io);
    if (world.needs.random) io(ck.m_RandomState);
    io(ck.m_Playing, ck.m_Reseted, ck.m_BehaviorContext.DeltaTime,
       ck.GetBehaviorManager()->m_BehaviorMaxIteration);
}

void groups(World& world, Archive& io) {
    each<CKGroup>(world.ck, CKCID_GROUP, [&](CKGroup& group) {
        const int n = io.count(group.GetObjectCount());
        if (io.loading()) group.Clear();
        for (int i = 0; i < n; ++i) {
            CKBeObject* member = io.loading() ? nullptr : group.GetObject(i);
            io.object(world.ck, member);
            if (io.loading() && group.AddObject(member) != CK_OK)
                throw std::runtime_error("group membership");
        }
    });
}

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

void scene_layout(World& world, Archive& io) {
    io.count(id(world.ck.GetCurrentScene()));
    each<CKBeObject>(world.ck, CKCID_BEOBJECT, [&](CKBeObject& o) {
        int n = io.count(o.GetScriptCount());
        for (int i = 0; i < n; ++i) io.count(id(o.GetScript(i)));
    });
    each<CKScene>(world.ck, CKCID_SCENE, [&](CKScene& scene) {
        io.count(scene.GetObjectCount());
        for (auto it = scene.GetObjectIterator(); !it.End(); it++) {
            io.count(it.GetObjectID());
            auto* initial = it.GetObjectDesc()->m_InitialValue;
            const int n = io.count(initial ? initial->ConvertToBuffer(nullptr) : 0);
            if (n > 0) {
                Bytes bytes(n);
                initial->ConvertToBuffer(bytes.data());
                io.bytes(bytes.data(), n);
            }
        }
    });
}

void scenes(World& world, Archive& io) {
    if (auto* level = world.ck.GetCurrentLevel()) Level::transfer(*level, io);
    each<CKScene>(world.ck, CKCID_SCENE, [&](CKScene& scene) {
        for (auto it = scene.GetObjectIterator(); !it.End(); it++)
            io(it.GetObjectDesc()->m_Flags);
        if (world.needs.camera) Scene::camera(scene, io);
        if (world.needs.picture) Scene::environment(scene, io);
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
