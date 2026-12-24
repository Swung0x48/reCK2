#include "reck2/own/engine_snapshot.hpp"

#include <algorithm>

#include "access.hpp"
#include "services.hpp"

namespace reck2::own {

namespace {

std::optional<std::string> say(const program::Module& m, const std::optional<Difference>& d) {
    return d ? std::optional(text(m, *d)) : std::nullopt;
}

bool same(const FrameRecord& a, const FrameRecord& b) {
    const auto one = [](const CKObjectHandle& x, const CKObjectHandle& y) { return x.Id == y.Id && x.Lifetime == y.Lifetime; };
    if (!std::ranges::equal(a.objects, b.objects, one) || a.next_frame.Size() != b.next_frame.Size())
        return false;
    auto j = b.next_frame.Begin();
    for (auto i = a.next_frame.Begin(); i != a.next_frame.End(); ++i, ++j)
        if (i.GetKey() != j.GetKey() || *i != *j)
            return false;
    return true;
}

}  // namespace

std::size_t EngineSnapshot::bytes() const {
    return scripts.bytes() + kept.size() + rows.size() * sizeof(Kept) + frame.objects.size() * sizeof(frame.objects[0]);
}

EngineSnapshots::EngineSnapshots(CKContext& context, std::span<const AddressRow> rows)
    : ck_(context), engine_(Access::engine(&context)), scripts_(engine_.scripts), rows_(rows) {}

program::ParamId EngineSnapshots::find(CK_ID object) const {
    return entry_as<program::Kind::Param>(engine_, ck_.GetObject(object));
}

const AddressRow* EngineSnapshots::row_of(CKParameter& value) const {
    CKObject* const owner = value.GetOwner();
    const CKGUID block = owner && owner->GetClassID() == CKCID_BEHAVIOR
                             ? static_cast<CKBehavior*>(owner)->GetPrototypeGuid()
                             : CKGUID();
    const auto row = std::ranges::find_if(rows_, [&](const AddressRow& r) {
        return r.type == value.GetGUID() && (r.block == CKGUID() || r.block == block);
    });
    return row == rows_.end() ? nullptr : &*row;
}

void EngineSnapshots::renumbered(CKObject& object) {
    if (const program::Ref entry = Access::entry(&object))
        program::set_object_id(engine_.scripts.module, entry, object.GetID());
}

void EngineSnapshots::take(EngineSnapshot& into) {
    scripts_.take(into.scripts);
    into.frame = frame_record(*ck_.GetBehaviorManager());
    into.rows.clear();
    into.kept.clear();
    if (rows_.empty())
        return;
    for (const program::ParamId id : into.scripts.addresses())
        if (CKParameter* const p = value(id))
            if (const AddressRow* const row = row_of(*p)) {
                row->save(*p, into.kept);
                into.rows.push_back({id, p->GetID(), row, static_cast<std::uint32_t>(into.kept.size())});
            }
}

std::optional<std::string> EngineSnapshots::check(const EngineSnapshot& from) {
    return say(engine_.scripts.module, scripts_.check(from.scripts));
}

std::optional<std::string> EngineSnapshots::put_back(const EngineSnapshot& from) {
    CKBehaviorManager& manager = *ck_.GetBehaviorManager();
    if (!fits(manager, from.frame))
        return "an active object of the frame record is gone";
    engine_.touched({});
    if (const std::optional<Difference> d =
            scripts_.put_back(from.scripts, [this](std::uint32_t object) { return find(object); }))
        return say(engine_.scripts.module, d);
    own::put_back(manager, from.frame);
    return {};
}

std::optional<std::string> EngineSnapshots::put_back_addresses(const EngineSnapshot& from) {
    std::uint32_t begin = 0;
    for (const EngineSnapshot::Kept& k : from.rows) {
        CKParameter* p = value(k.value);
        if (!p)
            p = value(find(k.object));
        if (!p || p->GetGUID() != k.row->type || !k.row->load(*p, std::span(from.kept).subspan(begin, k.end - begin)))
            return "what the parameter " + std::to_string(k.object) + " leads to was not put back";
        begin = k.end;
    }
    return {};
}

std::optional<std::string> EngineSnapshots::compare(const EngineSnapshot& a, const EngineSnapshot& b) const {
    if (const std::optional<Difference> d = ScriptSnapshots::compare(a.scripts, b.scripts))
        return say(engine_.scripts.module, d);
    return same(a.frame, b.frame) ? std::nullopt : std::optional<std::string>("the frame record differs");
}

std::vector<CKParameter*> EngineSnapshots::without_row(const EngineSnapshot& of) const {
    std::vector<CKParameter*> list;
    for (const program::ParamId id : of.scripts.addresses())
        if (const ParamValue* const v = engine_.scripts.nodes.value(id);
            v && std::ranges::any_of(v->bytes(), [](std::uint8_t byte) { return byte != 0; }))
            if (CKParameter* const p = value(id); p && !row_of(*p))
                list.push_back(p);
    return list;
}

}  // namespace reck2::own
