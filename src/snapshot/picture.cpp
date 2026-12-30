#include "world.hpp"
#include "RCKTargetCamera.h"
#include "RCKTargetLight.h"
#include "RCKMaterial.h"
#include "RCKMesh.h"
#include "RCKRenderContext.h"

namespace reck2::snapshot {

namespace {

struct Camera : RCKTargetCamera {
    static void transfer(RCKCamera& c, Archive& io) {
        io(c.*&Camera::m_Fov, c.*&Camera::m_FrontPlane, c.*&Camera::m_BackPlane,
           c.*&Camera::m_ProjectionType, c.*&Camera::m_OrthographicZoom, c.*&Camera::m_Width,
           c.*&Camera::m_Height);
        if (c.GetClassID() == CKCID_TARGETCAMERA) io(static_cast<RCKTargetCamera&>(c).*&Camera::m_Target);
    }
};

struct Light : RCKTargetLight {
    static void transfer(RCKLight& l, Archive& io) {
        io(l.*&Light::m_LightData, l.*&Light::m_Flags, l.*&Light::m_LightPower);
        if (l.GetClassID() == CKCID_TARGETLIGHT) io(static_cast<RCKTargetLight&>(l).*&Light::m_Target);
    }
};

struct Material : RCKMaterial {
    static void transfer(CKContext& ck, RCKMaterial& m, Archive& io) {
        io(m.*&Material::m_MaterialData, m.*&Material::m_SpecularColor);
        for (auto*& texture : m.*&Material::m_Textures) io.object(ck, texture);
        io(m.*&Material::m_TextureBlendMode, m.*&Material::m_TextureMinMode, m.*&Material::m_TextureMagMode,
           m.*&Material::m_SourceBlend, m.*&Material::m_DestBlend, m.*&Material::m_ShadeMode,
           m.*&Material::m_FillMode, m.*&Material::m_TextureAddressMode, m.*&Material::m_TextureBorderColor,
           m.*&Material::m_Flags, m.*&Material::m_AlphaRef);
        io.object(ck, m.*&Material::m_EffectParameter);
    }

    static void bindings(RCKMaterial& m, Archive& io) {
        auto fn = reinterpret_cast<uintptr_t>(m.*&Material::m_Callback);
        auto arg = reinterpret_cast<uintptr_t>(m.*&Material::m_CallbackArgument);
        io(fn, arg);
    }
};

// A callback is a constraint on this live world. Never install an old address.
void callbacks(Archive& io, CKCallbacksContainer* container) {
    if (!io.count(container != nullptr)) return;
    auto binding = [&](VxCallBack& cb) {
        auto fn = reinterpret_cast<uintptr_t>(cb.callback);
        auto arg = reinterpret_cast<uintptr_t>(cb.argument);
        io(fn, arg);
    };
    for (auto* list : {&container->m_PreCallBacks, &container->m_PostCallBacks}) {
        int n = io.count(list->Size());
        for (int i = 0; i < n; ++i) {
            binding((*list)[i]);
            io((*list)[i].temp);
        }
    }
    if (io.count(container->m_Callback != nullptr)) binding(*container->m_Callback);
}

struct Render : RCKRenderObject {
    static void bindings(RCKRenderObject& o, Archive& io) { callbacks(io, o.*&Render::m_Callbacks); }
};

struct Mesh : RCKMesh {
    static void bindings(RCKMesh& m, Archive& io) {
        callbacks(io, m.*&Mesh::m_RenderCallbacks);
        callbacks(io, m.*&Mesh::m_SubMeshCallbacks);
    }
};

}  // namespace

void render_layout(World& world, Archive& io) {
    auto& ck = world.ck;
    io.count(ck.GetManagerByGuid(RENDER_MANAGER_GUID) != nullptr);
    each<RCK3dEntity>(ck, CKCID_3DENTITY, [&](RCK3dEntity& e) { io.count(e.m_SceneGraphNode != nullptr); });
    each<RCKRenderContext>(ck, CKCID_RENDERCONTEXT, [&](RCKRenderContext& c) {
        io.count(c.m_RenderedScene != nullptr);
        if (!world.needs.picture) return;
        callbacks(io, &c.m_PreRenderCallBacks);
        callbacks(io, &c.m_PostRenderCallBacks);
        callbacks(io, &c.m_PostSpriteRenderCallBacks);
    });
    if (!world.needs.picture) return;
    each<RCKRenderObject>(ck, CKCID_RENDEROBJECT, [&](auto& o) { Render::bindings(o, io); });
    each<RCKMesh>(ck, CKCID_MESH, [&](auto& m) { Mesh::bindings(m, io); });
    each<RCKMaterial>(ck, CKCID_MATERIAL, [&](auto& m) { Material::bindings(m, io); });
}

void cameras(World& world, Archive& io) {
    if (world.needs.camera)
        each<RCKCamera>(world.ck, CKCID_CAMERA, [&](auto& c) { Camera::transfer(c, io); });
}

void lights(World& world, Archive& io) {
    if (world.needs.picture)
        each<RCKLight>(world.ck, CKCID_LIGHT, [&](auto& l) { Light::transfer(l, io); });
}

void materials(World& world, Archive& io) {
    if (world.needs.picture)
        each<RCKMaterial>(world.ck, CKCID_MATERIAL, [&](auto& m) { Material::transfer(world.ck, m, io); });
}

void textures(World& world, Archive& io) {
    if (!world.needs.picture) return;
    each<CKTexture>(world.ck, CKCID_TEXTURE, [&](auto& t) {
        io(t.m_CurrentSlot, t.m_TransColor, t.m_BitmapFlags);
    });
}

}  // namespace reck2::snapshot
