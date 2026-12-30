#include "world.hpp"
#include "RCK3dEntity.h"
#include "RCK2dEntity.h"
#include "RCKMesh.h"
#include "RCKRenderManager.h"
#include "RCKRenderContext.h"

namespace reck2::snapshot {

namespace {

struct Screen : RCK2dEntity {
    static void transfer(CKContext& ck, RCK2dEntity& e, Archive& io) {
        io.object(ck, e.*&Screen::m_Parent);
        io.object(ck, e.*&Screen::m_Material);
        io.objects(ck, e.*&Screen::m_Children);
        io(e.*&Screen::m_Rect, e.*&Screen::m_SourceRect, e.*&Screen::m_Flags, e.*&Screen::m_ZOrder);
        auto*& rect = e.*&Screen::m_HomogeneousRect;
        bool present = rect != nullptr;
        io(present);
        if (present && !rect) rect = new VxRect;
        if (!present && rect) {
            delete rect;
            rect = nullptr;
        }
        if (present) io(*rect);
    }
};

struct View : CKRenderedScene {
    static void transfer(World& world, CKRenderedScene& s, Archive& io) {
        if (world.needs.camera) io.object(world.ck, s.*&View::m_AttachedCamera);
        if (world.needs.picture)
            io(s.*&View::m_AmbientLight, s.*&View::m_FogMode, s.*&View::m_FogStart,
               s.*&View::m_FogEnd, s.*&View::m_FogDensity, s.*&View::m_FogColor);
    }
};

void node_ref(CKContext& ck, Archive& io, CKSceneGraphNode*& node, CKSceneGraphNode* root) {
    CK_ID key = io.loading() || !node ? 0 : node == root ? UINT32_MAX : id(node->m_Entity);
    io(key);
    if (io.loading()) {
        if (!key) node = nullptr;
        else if (key == UINT32_MAX) node = root;
        else node = static_cast<RCK3dEntity*>(ck.GetObject(key))->m_SceneGraphNode;
    }
}

void graph(CKContext& ck, Archive& io, CKSceneGraphNode& n, CKSceneGraphNode* root) {
    io(n.m_Flags, n.m_Index, n.m_Bbox, n.m_Priority, n.m_MaxPriority, n.m_RenderContextMask,
       n.m_EntityMask, n.m_ChildToBeParsedCount, n.m_TimeFpsCalc);
    node_ref(ck, io, n.m_Parent, root);
    int count = io.count(n.m_Children.Size());
    if (io.loading()) n.m_Children.Resize(count);
    for (int i = 0; i < count; ++i) node_ref(ck, io, n.m_Children[i], root);
}

}  // namespace

void screens(World& world, Archive& io) {
    if (!world.needs.picture) return;
    each<RCK2dEntity>(world.ck, CKCID_2DENTITY, [&](RCK2dEntity& e) { Screen::transfer(world.ck, e, io); });
}

void entities(World& world, Archive& io) {
    auto& ck = world.ck;
    auto* manager = static_cast<RCKRenderManager*>(ck.GetManagerByGuid(RENDER_MANAGER_GUID));
    auto* root = manager ? &manager->m_SceneGraphRootNode : nullptr;
    each<RCK3dEntity>(ck, CKCID_3DENTITY, [&](RCK3dEntity& e) {
        io.object(ck, e.m_Parent);
        io.objects(ck, e.m_Children);
        io(e.m_LocalMatrix, e.m_WorldMatrix, e.m_InverseWorldMatrix, e.m_MoveableFlags, e.m_3dEntityFlags,
           e.m_LocalBoundingBox, e.m_WorldBoundingBox, e.m_HierarchicalBox, e.m_RenderExtents, e.m_Place);
        io.object(ck, e.m_CurrentMesh);
        if (e.m_SceneGraphNode) graph(ck, io, *e.m_SceneGraphNode, root);
    });
    if (manager) {
        io.objects(ck, manager->m_MovedEntities);
        io.objects(ck, manager->m_Entities);
        graph(ck, io, *root, root);
        auto& list = root->m_TransparentObjects;
        int count = io.count(list.Size());
        if (io.loading()) list.Resize(count);
        for (int i = 0; i < count; ++i) {
            node_ref(ck, io, list[i].m_Node, root);
            io(list[i].m_ZhMin, list[i].m_ZhMax);
        }
    }
    each<RCKRenderContext>(ck, CKCID_RENDERCONTEXT, [&](RCKRenderContext& context) {
        if (context.m_RenderedScene) View::transfer(world, *context.m_RenderedScene, io);
        if (!world.needs.camera) return;
        // The view update tests boxes against these. It copies the camera's settings only after they change.
        io(context.m_Perspective, context.m_Zoom, context.m_Fov, context.m_NearPlane, context.m_FarPlane,
           context.m_ProjectionUpdated, context.m_ProjectionMatrix, context.m_ViewMatrix);
        if (io.loading()) {
            context.SetProjectionTransformationMatrix(context.m_ProjectionMatrix);
            context.SetViewTransformationMatrix(context.m_ViewMatrix);
        }
    });
}

}  // namespace reck2::snapshot
