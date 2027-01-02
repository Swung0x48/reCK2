#include "world.hpp"
#include "RCKMesh.h"
#include "RCKMaterial.h"
#include "RCKRenderManager.h"

namespace reck2::snapshot {

namespace {

struct Mesh : RCKMesh {
    static void layout(RCKMesh& m, Archive& io) {
        io.count((m.*&Mesh::m_Vertices).Size());
        io.count((m.*&Mesh::m_VertexColors).Size());
        io.count((m.*&Mesh::m_Faces).Size());
        io.count((m.*&Mesh::m_FaceVertexIndices).Size());
        io.count((m.*&Mesh::m_LineIndices).Size());
        auto* weights = m.*&Mesh::m_VertexWeights;
        io.count(weights ? weights->Size() : -1);
    }

    // Drawing changes both lists: a shadow is a channel of the floors under it, and the first draw builds the groups.
    using List = std::vector<CK_ID>;
    static const List& materials(RCKMesh& m, bool grouped, List& list) {
        list.clear();
        auto& channels = m.*&Mesh::m_MaterialChannels;
        auto& groups = m.*&Mesh::m_MaterialGroups;
        if (grouped)
            for (int i = 0; i < groups.Size(); ++i) list.push_back(groups[i] ? id(groups[i]->m_Material) : 0);
        else
            for (int i = 0; i < channels.Size(); ++i) list.push_back(id(channels[i].m_Material));
        return list;
    }

    static void transfer(Archive& io, List& list) {
        list.resize(io.count(static_cast<int>(list.size())));
        io.bytes(list.data(), list.size() * sizeof(CK_ID));
    }

    // The channels before the first other one stay as they are.
    static void put_channels(World& world, RCKMesh& m, Archive& io) {
        auto& ck = world.ck;
        auto& now = world.now;
        auto& want = world.want;
        materials(m, false, now);
        if (!io.loading()) return transfer(io, now);
        transfer(io, want);
        if (now == want) return;
        size_t same = std::ranges::mismatch(now, want).in1 - now.begin();
        for (size_t i = now.size(); i > same; --i) m.RemoveChannel(static_cast<int>(i) - 1);
        for (size_t i = same; i < want.size(); ++i) m.AddChannel(static_cast<CKMaterial*>(ck.GetObject(want[i])), FALSE);
        if (materials(m, false, now) != want) throw std::runtime_error("could not put back the material channels of a mesh");
    }

    static void write_groups(CKContext& ck, RCKMesh& m, const std::vector<CK_ID>& want) {
        auto& groups = m.*&Mesh::m_MaterialGroups;
        for (size_t i = 0; i < want.size(); ++i) {
            auto* material = static_cast<RCKMaterial*>(ck.GetObject(want[i]));
            if (i == static_cast<size_t>(groups.Size())) groups.PushBack(new CKMaterialGroup(material));
            else if (groups[i]) groups[i]->m_Material = material;
        }
    }

    // The faces of each material and, with several materials, a copy of their vertices. The mesh builds them from its
    // faces as for a first draw and drops the groups that no face uses.
    static void put_groups(World& world, RCKMesh& m, Archive& io, bool built, bool changed) {
        auto& ck = world.ck;
        auto& now = world.now;
        auto& want = world.want;
        materials(m, true, now);
        if (!io.loading()) return transfer(io, now);
        transfer(io, want);
        auto& groups = m.*&Mesh::m_MaterialGroups;
        auto flags = m.*&Mesh::m_Flags;
        bool copies = false;
        for (int i = 0; i < groups.Size(); ++i) copies |= groups[i] && groups[i]->m_RemapData;
        if (now == want && (!(flags & VXMESH_OPTIMIZED) || (built && !(changed && copies)))) return;
        auto valid = m.*&Mesh::m_Valid;
        auto mask = m.*&Mesh::m_FaceChannelMask;
        XArray<CKFace> faces = m.*&Mesh::m_Faces;
        write_groups(ck, m, want);
        m.*&Mesh::m_Flags &= ~VXMESH_OPTIMIZED;
        m.GetMaterialCount();
        if (!(flags & VXMESH_OPTIMIZED)) {  // not drawn yet: with the groups that no face uses
            write_groups(ck, m, want);
            m.*&Mesh::m_Faces = faces;
        }
        if (materials(m, true, now) != want) throw std::runtime_error("could not put back the material groups of a mesh");
        m.*&Mesh::m_Flags = flags;
        m.*&Mesh::m_Valid = valid;
        m.*&Mesh::m_FaceChannelMask = mask;
    }

    static void transfer(World& world, RCKMesh& m, Archive& io) {
        bool built = m.*&Mesh::m_Flags & VXMESH_OPTIMIZED;
        bool changed = false;
        put_channels(world, m, io);
        io(m.*&Mesh::m_Flags, m.*&Mesh::m_BaryCenter, m.*&Mesh::m_Radius, m.*&Mesh::m_LocalBox,
           m.*&Mesh::m_Valid, m.*&Mesh::m_DrawFlags, m.*&Mesh::m_FaceChannelMask);
        // Only large arrays share storage.
        auto shared = [&](std::span<const unsigned char> first, unsigned char* bytes, size_t n) {
            bool same = !io.loading() && first.size() == n && !std::memcmp(bytes, first.data(), n);
            io(same);
            if (!same) {
                io.bytes(bytes, n);
                changed = true;
            } else if (io.loading()) {
                if (first.size() != n) throw std::runtime_error("mesh baseline changed");
                if (std::memcmp(bytes, first.data(), n)) {
                    std::memcpy(bytes, first.data(), n);
                    changed = true;
                }
            }
        };
        auto& geometry = world.geometry[m.GetID()];
        size_t index = 0;
        auto bulk = [&](auto* data, int count) {
            size_t n = count * sizeof(*data);
            if (!n) return;
            auto* bytes = reinterpret_cast<unsigned char*>(data);
            if (index == geometry.size()) geometry.emplace_back(bytes, bytes + n);
            shared(geometry[index++], bytes, n);
        };
        auto array = [&](auto& a) { bulk(a.Begin(), a.Size()); };
        auto& vertices = m.*&Mesh::m_Vertices;
        array(vertices);
        array(m.*&Mesh::m_VertexColors);
        array(m.*&Mesh::m_Faces);
        array(m.*&Mesh::m_FaceVertexIndices);
        array(m.*&Mesh::m_LineIndices);
        if (auto* weights = m.*&Mesh::m_VertexWeights) array(*weights);
        put_groups(world, m, io, built, changed);
        auto& channels = m.*&Mesh::m_MaterialChannels;
        for (int i = 0; i < channels.Size(); ++i) {
            auto& ch = channels[i];
            io(ch.m_Flags, ch.m_SourceBlend, ch.m_DestBlend);
            if (ch.m_UVs) {
                auto* bytes = reinterpret_cast<unsigned char*>(ch.m_UVs);
                size_t n = vertices.Size() * sizeof(*ch.m_UVs);
                auto [first, added] = world.channel_uvs.try_emplace({m.GetID(), id(ch.m_Material)});
                if (added) first->second.assign(bytes, bytes + n);
                shared(first->second, bytes, n);
            }
            auto*& faces = ch.m_FaceIndices;
            int count = io.count(faces ? faces->Size() : -1);
            if (io.loading()) {
                if (count >= 0 && !faces) faces = new XArray<CKWORD>;
                if (count < 0) {
                    delete faces;
                    faces = nullptr;
                } else faces->Resize(count);
            }
            if (faces) io.bytes(faces->Begin(), count * sizeof(CKWORD));
        }
        auto& active = m.*&Mesh::m_ActiveTextureChannels;
        int count = io.count(active.Size());
        if (io.loading()) active.Resize(count);
        io.bytes(active.Begin(), count * sizeof(int));
        if (io.loading()) {
            m.*&Mesh::m_VertexBufferReady = FALSE;
            m.*&Mesh::m_IndexBufferReady = FALSE;
        }
    }
};

RCKRenderManager* renderer(World& world) {
    return static_cast<RCKRenderManager*>(world.ck.GetManagerByGuid(RENDER_MANAGER_GUID));
}

template<class F>
void each_written(World& world, F f) {
    auto* manager = renderer(world);
    snapshot::each_written(world, world.meshes, CKCID_MESH, manager ? &manager->m_WrittenMeshes : nullptr,
                           manager ? &manager->m_WrittenMeshesTaken : nullptr, f);
}

}  // namespace

void mesh_layout(World& world, Archive& io) {
    if (world.needs.picture)
        each<RCKMesh>(world.ck, CKCID_MESH, [&](auto& mesh) { Mesh::layout(mesh, io); });
}

// The sizes change by a write, and a mesh that is written comes into the list. One that is there already can be written again.
World::Key mesh_layout_key(World& world) {
    auto* manager = renderer(world);
    return {world.needs.picture && manager && !manager->m_WrittenMeshes.Size() ? CKQWORD(manager->m_MeshesListed) + 1 : 0};
}

void take_meshes(World& world, Records& into) {
    if (!world.needs.picture) return;
    auto& last = world.meshes;
    each_written(world, [&](CKDWORD i) {
        Archive io(world.buffer);
        Mesh::transfer(world, *last.all[i], io);
        const auto now = io.written();
        if (i >= last.records.size() || !std::ranges::equal(last.records[i], now))
            last.records.set(i, std::make_shared<const Bytes>(now.begin(), now.end()));
    });
    into = last.records;
}

void put_meshes(World& world, const Records& from) {
    if (!world.needs.picture) return;
    auto& last = world.meshes;
    const auto put = [&](size_t i) {
        Archive io(from[i]);
        Mesh::transfer(world, *last.all[i], io);
        io.finish();
    };
    each_written(world, put);
    last.records.each_other(from, put);
    last.records = from;
    // Putting one back writes through its own functions, which say so.
    if (auto* manager = renderer(world)) {
        for (auto* mesh : manager->m_WrittenMeshes) mesh->m_Written = FALSE;
        manager->m_WrittenMeshes.Resize(0);
    }
}

}  // namespace reck2::snapshot
