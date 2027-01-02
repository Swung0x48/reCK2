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

namespace {

void entity(CKContext& ck, RCK3dEntity& e, CKSceneGraphNode* root, Archive& io) {
    io.object(ck, e.m_Parent);
    io.objects(ck, e.m_Children);
    io(e.m_LocalMatrix, e.m_WorldMatrix, e.m_InverseWorldMatrix, e.m_MoveableFlags, e.m_3dEntityFlags,
       e.m_LocalBoundingBox, e.m_WorldBoundingBox, e.m_HierarchicalBox, e.m_RenderExtents, e.m_Place);
    // Only an entity that is followed has a matrix of its last frame. The manager writes it anew before each frame.
    if (io.loading() && !(e.m_3dEntityFlags & CK_3DENTITY_UPDATELASTFRAME)) {
        delete e.m_LastFrameMatrix;
        e.m_LastFrameMatrix = nullptr;
    }
    io.object(ck, e.m_CurrentMesh);
    if (e.m_SceneGraphNode) graph(ck, io, *e.m_SceneGraphNode, root);
}

RCKRenderManager* renderer(World& world) {
    return static_cast<RCKRenderManager*>(world.ck.GetManagerByGuid(RENDER_MANAGER_GUID));
}

template<class F>
void each_written(World& world, F f) {
    auto* manager = renderer(world);
    snapshot::each_written(world, world.entities, CKCID_3DENTITY, manager ? &manager->m_WrittenEntities : nullptr,
                           manager ? &manager->m_WrittenTaken : nullptr, f);
}

}  // namespace

void take_entities(World& world, Records& into) {
    auto& e = world.entities;
    auto* manager = renderer(world);
    each_written(world, [&](CKDWORD i) {
        Archive io(world.buffer);
        entity(world.ck, *e.all[i], manager ? &manager->m_SceneGraphRootNode : nullptr, io);
        const auto now = io.written();
        if (i >= e.records.size() || !std::ranges::equal(e.records[i], now))
            e.records.set(i, std::make_shared<const Bytes>(now.begin(), now.end()));
    });
    into = e.records;
}

void put_entities(World& world, const Records& from) {
    auto& e = world.entities;
    auto* manager = renderer(world);
    const auto put = [&](size_t i) {
        Archive io(from[i]);
        entity(world.ck, *e.all[i], manager ? &manager->m_SceneGraphRootNode : nullptr, io);
        io.finish();
    };
    each_written(world, put);
    e.records.each_other(from, put);
    e.records = from;
}

std::string compare_records(const Image& a, const Image& b, Records Image::*of, CK_CLASSID base) {
    const auto &x = a.*of, &y = b.*of;
    size_t i = 0;
    auto& classes = a.objects.who->classes;
    for (int c = 1; c < classes.size() && i < x.size(); ++c) {
        if (c != base && !CKIsChildClassOf(c, base)) continue;
        auto& list = *classes[c];
        for (size_t k = 0; k < list.ids.size(); ++k, ++i)
            if (!x.shares(y, i) && x[i] != y[i])
                return label(list.ids[k], list.names[k]->c_str()) + " at byte " +
                       std::to_string(std::ranges::mismatch(x[i], y[i]).in1 - x[i].begin()) + " of its record";
    }
    return {};
}

void screens(World& world, Archive& io) {
    each<RCK2dEntity>(world.ck, CKCID_2DENTITY, [&](RCK2dEntity& e) { Screen::transfer(world.ck, e, io); });
}

World::Key screens_key(World& world) {
    auto* manager = renderer(world);
    return {manager ? CKQWORD(manager->m_ScreenWrites) + 1 : 0};
}

// What belongs to no single entity.
void scene_graph(World& world, Archive& io) {
    auto& ck = world.ck;
    if (auto* manager = renderer(world)) {
        auto* root = &manager->m_SceneGraphRootNode;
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
