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
    world.indirect = world.scripts.indirect(saved);
    for (auto* p : world.indirect) {
        auto g = p->GetGUID();
        if (dependency(g) || g == CKPGUID_OBJECTARRAY || g == CKPGUID_2DCURVE || g == CKPGUID_STATECHUNK) {
            if (!pointer<void>(*p))
                issues.push_back({p, nullptr, "missing CK value storage"});
            continue;
        }
        CKBaseManager* owner = nullptr;
        for (auto& section : world.managers) {
            if (!section.support || !section.support->Owns(p)) continue;
            if (owner) issues.push_back({p, section.owner, "more than one manager claims this parameter"});
            owner = section.owner;
        }
        if (!owner && std::ranges::any_of(value(*p), [](auto b) { return b != 0; })) {
            std::string reason = "non-null indirect value without a manager";
            if (auto* parent = p->GetOwner()) reason += " on " + label(parent->GetID(), parent->GetName());
            issues.push_back({p, nullptr, std::move(reason)});
        }
    }
}

void dependencies(World& world, Archive& io) {
    for (auto* p : world.indirect) {
        io.count(p->GetID());
        auto g = p->GetGUID();
        io(g);
        if (dependency(g)) {
            auto& options = *pointer<CKDependencies>(*p);
            io(options.m_Flags);
            int n = io.count(options.Size());
            io.bytes(options.Begin(), n * sizeof(CKDWORD));
        }
    }
}

void heap(World& world, Archive& io) {
    for (auto* p : world.indirect) {
        auto g = p->GetGUID();
        if (g == CKPGUID_OBJECTARRAY) {
            auto& ids = *pointer<XObjectArray>(*p);
            int n = io.count(ids.Size());
            if (io.loading()) ids.Resize(n);
            io.bytes(ids.Begin(), n * sizeof(CK_ID));
        } else if (g == CKPGUID_2DCURVE || g == CKPGUID_STATECHUNK) {
            chunk(*p, io);
        }
    }
}

}  // namespace reck2::snapshot
