#include "world.hpp"
#include "RCKMesh.h"
#include "RCKMaterial.h"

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
        auto& channels = m.*&Mesh::m_MaterialChannels;
        io.count(channels.Size());
        for (int i = 0; i < channels.Size(); ++i) {
            io.count(id(channels[i].m_Material));
            io.count(channels[i].m_UVs != nullptr);
        }
        auto& groups = m.*&Mesh::m_MaterialGroups;
        io.count(groups.Size());
        for (int i = 0; i < groups.Size(); ++i) io.count(groups[i] ? id(groups[i]->m_Material) : 0);
    }

    static void transfer(RCKMesh& m, Archive& io, std::vector<Bytes>& base, size_t& index) {
        io(m.*&Mesh::m_Flags, m.*&Mesh::m_BaryCenter, m.*&Mesh::m_Radius, m.*&Mesh::m_LocalBox,
           m.*&Mesh::m_Valid, m.*&Mesh::m_DrawFlags, m.*&Mesh::m_FaceChannelMask);
        // Only large arrays share storage. Direct vertex edits need no notification.
        auto bulk = [&](auto* data, int count) {
            size_t n = count * sizeof(*data);
            if (!n) return;
            auto* bytes = reinterpret_cast<unsigned char*>(data);
            if (index == base.size()) base.emplace_back(bytes, bytes + n);
            auto& first = base[index++];
            bool same = !io.loading() && first.size() == n && !std::memcmp(bytes, first.data(), n);
            io(same);
            if (!same) io.bytes(bytes, n);
            else if (io.loading()) {
                if (first.size() != n) throw std::runtime_error("mesh baseline changed");
                if (std::memcmp(bytes, first.data(), n)) std::memcpy(bytes, first.data(), n);
            }
        };
        auto array = [&](auto& a) { bulk(a.Begin(), a.Size()); };
        auto& vertices = m.*&Mesh::m_Vertices;
        array(vertices);
        array(m.*&Mesh::m_VertexColors);
        array(m.*&Mesh::m_Faces);
        array(m.*&Mesh::m_FaceVertexIndices);
        array(m.*&Mesh::m_LineIndices);
        if (auto* weights = m.*&Mesh::m_VertexWeights) array(*weights);
        auto& channels = m.*&Mesh::m_MaterialChannels;
        for (int i = 0; i < channels.Size(); ++i) {
            auto& ch = channels[i];
            io(ch.m_Flags, ch.m_SourceBlend, ch.m_DestBlend);
            if (ch.m_UVs) bulk(ch.m_UVs, vertices.Size());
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

}  // namespace

void mesh_layout(World& world, Archive& io) {
    if (world.needs.picture)
        each<RCKMesh>(world.ck, CKCID_MESH, [&](auto& mesh) { Mesh::layout(mesh, io); });
}

void meshes(World& world, Archive& io) {
    if (!world.needs.picture) return;
    size_t index = 0;
    each<RCKMesh>(world.ck, CKCID_MESH, [&](auto& m) { Mesh::transfer(m, io, world.geometry, index); });
}

}  // namespace reck2::snapshot
