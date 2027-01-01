#include "reck2/own/engine_snapshot.hpp"

#include <algorithm>

#include "access.hpp"
#include "services.hpp"

namespace reck2::own {

namespace {

std::optional<std::string> say(const program::Module& m, const std::optional<Difference>& d) {
    return d ? std::optional(text(m, *d)) : std::nullopt;
}

bool same(const FrameRecord& a, const FrameRecord& b, bool lives) {
    const auto one = [&](const CKObjectHandle& x, const CKObjectHandle& y) { return x.Id == y.Id && (!lives || x.Lifetime == y.Lifetime); };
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
    return scripts.bytes() + frame.objects.size() * sizeof(frame.objects[0]) + at_rest.size() * sizeof(at_rest[0]);
}

std::weak_ptr<const std::uint64_t> EngineSnapshots::generation(CKContext& context) {
    auto& generation = Access::engine(&context).generation;
    if (!generation) generation = std::make_shared<std::uint64_t>(0);
    return generation;
}

EngineSnapshots::EngineSnapshots(CKContext& context)
    : ck_(context), engine_(Access::engine(&context)),
      scripts_(engine_.scripts, [&engine = engine_](program::ParamId id) {
          auto* p = static_cast<CKParameter*>(engine.object(id));
          return p && indirect_parent(*p->m_Context->GetParameterManager(), p->GetParameterType());
      }) {}

bool EngineSnapshots::indirect_parent(CKParameterManager& types, const CKParameterTypeDesc* type) {
    if (!type || !type->DerivedFrom.IsValid()) return false;
    for (int left = types.GetParameterTypesCount(); left && type->DerivedFrom.IsValid(); --left) {
        type = types.GetParameterTypeDescription(type->DerivedFrom);
        if (!type) break;
        if (value_kind(*type) == ValueKind::Address) return true;
    }
    return false;
}

void EngineSnapshots::renumbered(CKObject& object) {
    if (const program::Ref entry = Access::entry(&object))
        program::set_object_id(engine_.scripts.module, entry, object.GetID());
}

void EngineSnapshots::take(EngineSnapshot& into) {
    engine_.sleepers.settle();
    scripts_.take(into.scripts);
    into.frame = frame_record(*ck_.GetBehaviorManager());
    into.at_rest.clear();
    if (engine_.runner)
        engine_.runner->at_rest(into.at_rest);
}

std::optional<std::string> EngineSnapshots::unmarked() {
    engine_.sleepers.settle();
    return scripts_.unmarked();
}

std::optional<std::string> EngineSnapshots::check(const EngineSnapshot& from) {
    return say(engine_.scripts.module, scripts_.check(from.scripts));
}

std::optional<std::string> EngineSnapshots::check_values(const EngineSnapshot& from, std::span<const CK_ID> creating) {
    return say(engine_.scripts.module, scripts_.check_values(from.scripts, [this](std::uint32_t object) {
        return entry_as<program::Kind::Param>(engine_, ck_.GetObject(object));
    }, creating));
}

std::optional<std::string> EngineSnapshots::put_back(const EngineSnapshot& from) {
    return put_back(from, from.frame);
}

std::optional<std::string> EngineSnapshots::put_back(const EngineSnapshot& from, const FrameRecord& frame) {
    CKBehaviorManager& manager = *ck_.GetBehaviorManager();
    if (!fits(manager, frame))
        return "an active object of the frame record is gone";
    engine_.touched({});
    if (const std::optional<Difference> d =
            scripts_.put_back(from.scripts, [this](std::uint32_t object) {
            return entry_as<program::Kind::Param>(engine_, ck_.GetObject(object));
        }))
        return say(engine_.scripts.module, d);
    own::put_back(manager, frame);
    if (engine_.runner)
        engine_.runner->put_to_rest(from.at_rest);
    return {};
}

std::optional<std::string> EngineSnapshots::compare(const EngineSnapshot& a, const EngineSnapshot& b, bool lives) const {
    if (const std::optional<Difference> d = ScriptSnapshots::compare(a.scripts, b.scripts))
        return say(engine_.scripts.module, d);
    return same(a.frame, b.frame, lives) ? std::nullopt : std::optional<std::string>("the frame record differs");
}

const std::vector<CKParameter*>& EngineSnapshots::indirect(const EngineSnapshot* saved) {
    // Only plain parameters may be created or removed. Load checks their
    // layout separately and checks this list against the saved IDs and types.
    const bool today = !saved || scripts_.in_place(saved->scripts);
    if (today && listed_ == layout()) return indirect_;
    listed_ = today ? layout() : 0;
    indirect_.clear();
    const auto& ids = saved ? saved->scripts.addresses() : scripts_.addresses();
    for (const auto id : ids) {
        if (!engine_.scripts.nodes.value(id)) continue;
        if (auto* object = engine_.object(id)) indirect_.push_back(static_cast<CKParameter*>(object));
    }
    return indirect_;
}

std::vector<CKParameter*> EngineSnapshots::addresses(const EngineSnapshot& of) const {
    std::vector<CKParameter*> list;
    for (const program::ParamId id : of.scripts.addresses())
        if (const ParamValue* const v = engine_.scripts.nodes.value(id);
            v && std::ranges::any_of(v->bytes(), [](std::uint8_t byte) { return byte != 0; }))
            if (CKObject* const p = engine_.object(id))
                list.push_back(static_cast<CKParameter*>(p));
    return list;
}

}  // namespace reck2::own
