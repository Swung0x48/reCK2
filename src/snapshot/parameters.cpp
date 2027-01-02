#include "world.hpp"
#include "../classes/access.hpp"

namespace reck2::snapshot {

namespace {

bool dependency(CKGUID g) {
    return g == CKPGUID_COPYDEPENDENCIES || g == CKPGUID_DELETEDEPENDENCIES ||
           g == CKPGUID_SAVEDEPENDENCIES || g == CKPGUID_REPLACEDEPENDENCIES;
}

auto value(CKParameter& p) {
    return own::Access::value(p).bytes();
}

template<class T>
T* pointer(CKParameter& p) {
    T* result = nullptr;
    auto bytes = value(p);
    if (bytes.size() == sizeof(result)) std::memcpy(&result, bytes.data(), sizeof(result));
    return result;
}

// The points as they are: writing a chunk and reading it makes them anew and measures the curve.
struct CurvePoint : CK2dCurvePoint {
    static CK2dCurve*& curve(CK2dCurvePoint& p) { return p.*&CurvePoint::m_Curve; }
};
struct Curve : CK2dCurve {
    static void transfer(CK2dCurve& curve, Archive& io) {
        auto& points = curve.*&Curve::m_ControlPoints;
        const int n = io.count(points.Size());
        if (io.loading()) points.Resize(n);
        for (auto& live : points) {
            auto point = live;
            CurvePoint::curve(point) = nullptr;
            io.bytes(&point, sizeof(point));
            CurvePoint::curve(point) = &curve;
            if (io.loading()) live = point;
        }
        io(curve.*&Curve::m_Length, curve.*&Curve::FittingCoef);
    }
};

void chunk(CKParameter& p, Archive& io) {
    auto save_load = p.GetParameterType()->SaveLoadFunction;
    CKStateChunk* data = nullptr;
    Bytes bytes;
    if (!io.loading()) {
        save_load(&p, &data, FALSE);
        if (!data) throw std::runtime_error("cannot save " + label(p.GetID(), p.GetName()));
        bytes.resize(data->ConvertToBuffer(nullptr));
        data->ConvertToBuffer(bytes.data());
        DeleteCKStateChunk(data);
    }
    int n = io.count(static_cast<int>(bytes.size()));
    if (io.loading()) bytes.resize(n);
    io.bytes(bytes.data(), n);
    if (io.loading()) {
        data = CreateCKStateChunk(CK_CLASSID(0), nullptr);
        if (!data || !data->ConvertFromBuffer(bytes.data())) {
            if (data) DeleteCKStateChunk(data);
            throw std::runtime_error("cannot load " + label(p.GetID(), p.GetName()));
        }
        data->StartRead();
        save_load(&p, &data, TRUE);
        if (data) DeleteCKStateChunk(data);
    }
}

}  // namespace

void parameters(World& world, Issues& issues, const own::EngineSnapshot* saved) {
    using Keeper = World::Keeper;
    world.indirect = world.scripts.indirect(saved);
    const auto find = [&](CKParameter* p) {
        auto g = p->GetGUID();
        if (dependency(g) || g == CKPGUID_OBJECTARRAY || g == CKPGUID_2DCURVE || g == CKPGUID_STATECHUNK) return Keeper::Heap;
        auto keeper = Keeper::Nobody;
        for (auto& section : world.managers) {
            if (!section.support || !section.support->Owns(p)) continue;
            if (keeper == Keeper::Manager)
                issues.push_back({p, section.owner, "more than one manager claims this parameter"});
            keeper = Keeper::Manager;
        }
        return keeper;
    };
    // What was found for a parameter of a script holds until an edit. Others can be new ones at an old address.
    const auto version = world.scripts.version();
    if (world.asked_at != version) world.asked.clear();
    world.asked_at = version;
    world.asked.resize(world.indirect.size());
    world.keepers.resize(world.indirect.size());
    world.in_heap.clear();
    for (size_t i = 0; i < world.asked.size(); ++i) {
        auto* p = world.indirect[i];
        if (world.asked[i] != p) {
            const auto before = issues.size();
            world.keepers[i] = find(p);
            auto* owner = p->GetOwner();
            const bool stays = issues.size() == before && owner &&
                               (owner->GetClassID() == CKCID_BEHAVIOR || owner->GetClassID() == CKCID_PARAMETEROPERATION);
            world.asked[i] = stays ? p : nullptr;
        }
        if (world.keepers[i] == Keeper::Heap) {
            world.in_heap.push_back(p);
            if (!pointer<void>(*p)) issues.push_back({p, nullptr, "missing CK value storage"});
        }
        if (world.keepers[i] != Keeper::Nobody || std::ranges::all_of(value(*p), [](auto b) { return b == 0; })) continue;
        // A manager can have come to own it since: only a refusal needs the answer of today.
        if (world.keepers[i] = find(p); world.keepers[i] != Keeper::Nobody) continue;
        std::string reason = "non-null indirect value without a manager";
        if (auto* parent = p->GetOwner()) reason += " on " + label(parent->GetID(), parent->GetName());
        issues.push_back({p, nullptr, std::move(reason)});
    }
}

void indirect(World& world, Archive& io) {
    for (auto* p : world.indirect) {
        io.count(p->GetID());
        auto g = p->GetGUID();
        io(g);
    }
}
World::Key indirect_key(World& world) { return {world.scripts.listed()}; }

void dependencies(World& world, Archive& io) {
    for (auto* p : world.in_heap) {
        if (!dependency(p->GetGUID())) continue;
        auto& options = *pointer<CKDependencies>(*p);
        io(options.m_Flags);
        int n = io.count(options.Size());
        io.bytes(options.Begin(), n * sizeof(CKDWORD));
    }
}

void heap(World& world, Archive& io) {
    for (auto* p : world.in_heap) {
        auto g = p->GetGUID();
        if (g == CKPGUID_OBJECTARRAY) {
            auto& ids = *pointer<XObjectArray>(*p);
            int n = io.count(ids.Size());
            if (io.loading()) ids.Resize(n);
            io.bytes(ids.Begin(), n * sizeof(CK_ID));
        } else if (g == CKPGUID_2DCURVE) {
            Curve::transfer(*pointer<CK2dCurve>(*p), io);
        } else if (g == CKPGUID_STATECHUNK) {
            chunk(*p, io);
        }
    }
}

}  // namespace reck2::snapshot
