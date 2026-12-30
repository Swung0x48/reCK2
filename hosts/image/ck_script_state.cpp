#include "ck_script_state.h"

#include <algorithm>

namespace reck2::own {
namespace {

// Only these two block locals hold plain records. Other buffers may contain addresses.
bool value_buffer(CKParameter *p) {
    CKBehavior *block = CKBehavior::Cast(p->GetOwner());
    if (!block) return false;
    const CKGUID guid = block->GetPrototypeGuid();
    return (guid == CKGUID(0x7f0517c2, 0x52cc76bb) && block->GetLocalParameter(0) == p) ||  // TT Simple Shadow
           (guid == CKGUID(0x36106bd9, 0x51813906) && block->GetLocalParameter(1) == p);    // TT Extra
}

// Studio saves dependencies, heap values and opaque block state separately.
bool plain(CKParameter *p) {
    const CKGUID g = p->GetGUID();
    if (g == CKPGUID_VOIDBUF) return value_buffer(p);
    if (g == CKPGUID_COPYDEPENDENCIES || g == CKPGUID_DELETEDEPENDENCIES || g == CKPGUID_SAVEDEPENDENCIES ||
        g == CKPGUID_REPLACEDEPENDENCIES || g == CKPGUID_POINTER || g == CKPGUID_OBJECTARRAY ||
        g == CKPGUID_2DCURVE)
        return false;
    const auto *type = p->GetParameterType();
    return !type || (type->dwFlags & CKPARAMETERTYPE_STRUCT) || !type->SaveLoadFunction ||
           !(type->CreateDefaultFunction || type->DeleteFunction);
}

}  // namespace

EngineSnapshots::EngineSnapshots(CKContext &context) : ck_(context), image_(&context, plain) {
    ck_.SetScriptListener(&image_);
}

EngineSnapshots::~EngineSnapshots() { ck_.SetScriptListener(nullptr); }

void EngineSnapshots::take(EngineSnapshot &into) {
    image_.Save(into.scripts);
    auto &frame = into.frame;
    frame.clear();
    auto &manager = *ck_.GetBehaviorManager();
    for (auto *list : {&manager.m_BeObjects, &manager.m_Behaviors}) {
        frame.push_back(list->Size());
        for (int i = 0; i < list->Size(); ++i) frame.push_back((*list)[i]->GetID());
    }
    // Hash table order is not part of the state.
    std::vector<std::pair<uint32_t, int>> next;
    for (auto it = manager.m_BeObjectNextFrame.Begin(); it != manager.m_BeObjectNextFrame.End(); ++it)
        next.emplace_back(it.GetKey(), *it);
    std::sort(next.begin(), next.end());
    frame.push_back(static_cast<uint32_t>(next.size()));
    for (auto [key, value] : next) {
        frame.push_back(key);
        frame.push_back(value);
    }
}

std::optional<std::string> EngineSnapshots::check(const EngineSnapshot &from) {
    std::string why;
    if (!image_.Accepts(from.scripts, why)) return why;
    return {};
}

std::optional<std::string> EngineSnapshots::put_back(const EngineSnapshot &from) {
    std::string why;
    image_.Restored();   // Restoring other parts may write directly to CK's objects.
    if (!image_.Restore(from.scripts, why)) return why;
    auto &manager = *ck_.GetBehaviorManager();
    auto it = from.frame.begin();
    for (auto *list : {&manager.m_BeObjects, &manager.m_Behaviors}) {
        list->Resize(0);
        for (auto n = *it++; n; --n) {
            auto *object = ck_.GetObject(*it++);
            if (!object) return "missing object in behavior manager";
            list->PushBack(object);
        }
    }
    manager.m_BeObjectNextFrame.Clear();
    for (auto n = *it++; n; --n) {
        const auto key = *it++;
        manager.m_BeObjectNextFrame.Insert(key, static_cast<int>(*it++), TRUE);
    }
    return {};
}

std::optional<std::string> EngineSnapshots::compare(const EngineSnapshot &a, const EngineSnapshot &b) const {
    if (auto item = image::first_difference(a.scripts, b.scripts))
        return (item->kind == image::ItemKind::Value ? "parameters: id " : "behaviours: id ") + std::to_string(item->object);
    if (a.frame != b.frame) return "behavior manager";
    return {};
}

std::vector<CKParameter *> EngineSnapshots::addresses(const EngineSnapshot &) const {
    std::vector<CKParameter *> out;
    const auto &all = ck_.GetObjectListByType(CKCID_PARAMETER, TRUE);
    for (int i = 0; i < all.Size(); ++i) {
        auto *p = static_cast<CKParameter *>(all[i]);
        const CKGUID g = p->GetGUID();
        if (g != CKPGUID_POINTER && (g != CKPGUID_VOIDBUF || value_buffer(p))) continue;
        const auto *data = static_cast<const uint8_t *>(p->GetReadDataPtr(FALSE));
        if (data && std::any_of(data, data + p->GetDataSize(), [](auto byte) { return byte != 0; })) out.push_back(p);
    }
    return out;
}

void EngineSnapshots::export_parts(std::vector<uint8_t> &behaviors, std::vector<uint8_t> &links, std::vector<uint8_t> &values) {
    image_.Export(behaviors, links, values);
}

bool EngineSnapshots::verify(std::string &error) {
    image::Saved incremental, full;
    image_.Save(incremental);
    image_.Restored();
    image_.Save(full);
    if (auto item = image::first_difference(incremental, full)) {
        error = "script image differs from CK at object " + std::to_string(item->object);
        return false;
    }
    return true;
}

}  // namespace reck2::own
