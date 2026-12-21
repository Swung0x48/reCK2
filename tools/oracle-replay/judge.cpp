// The frame-diff judge (docs/impl/n3-compile.md C5; docs/spec/lean-code.md
// section 13): a record whose graph Executes all ran on a path to their end,
// its net change (the start after the x lines against the end, both as the
// record gives them) slot by slot against what its paths derive
// (lean::derive): an exact slot must end with the derived value; a "may"
// slot, and a parameter in some local call's reach, may change; any other
// slot or parameter must not. EXECUTEDLASTFRAME is not a slot: its clear at
// the frame start is not the execution's.

#include <algorithm>
#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "reck2/lean/derive.hpp"
#include "reck2/program/flags.hpp"
#include "replayer.hpp"

namespace reck2::oracle {

namespace pg = reck2::program;

namespace {

// The scheduler slots of one mirror item, with their values as its file value
// gives them, and the other state bits of a flag word (one more slot, never
// the scheduler's; a bookkeeping item has none).
struct ItemSlots {
    std::vector<std::pair<lean::Slot, lean::SlotValue>> slots;
    std::optional<std::uint64_t> other;
};

// The entries of a graph's list at the positions a bookkeeping value lists.
template <typename Id>
std::vector<pg::Ref> at_positions(const Bytes& v, std::size_t& pos, const std::vector<Id>& list) {
    std::vector<pg::Ref> out;
    const std::uint32_t n = u32_at(v, pos);
    pos += 4;
    for (std::uint32_t k = 0; k < n && pos + 4 <= v.size(); ++k, pos += 4) {
        const std::uint32_t at = u32_at(v, pos);
        out.push_back(at < list.size() ? pg::Ref(list[at]) : pg::Ref{});
    }
    return out;
}

// nullopt for an item that holds no scheduler slot (a parameter).
std::optional<ItemSlots> slots_of(const pg::Module& m, const state::ItemRef& item, const Bytes& v) {
    namespace bf = pg::behavior_flags;
    ItemSlots s;
    const auto bit = [](std::uint32_t word, std::uint32_t b) { return lean::SlotValue{(word & b) != 0 ? 1 : 0, {}}; };
    switch (item.kind) {
    case state::ItemKind::BehaviorFlags: {
        const std::uint32_t f = u32_at(v, 0);
        std::uint32_t mine = bf::ExecutedLastFrame;
        for (const auto& [b, field] : lean::FlagFields) {
            s.slots.push_back({{item.entry, field}, bit(f, b)});
            mine |= b;
        }
        s.other = f & ~mine;
        return s;
    }
    case state::ItemKind::InputIo:
    case state::ItemKind::OutputIo: {
        const std::uint32_t f = u32_at(v, 0);
        s.slots.push_back({{item.entry, lean::Field::Io}, bit(f, pg::object_flags::IoActive)});
        s.other = f & ~pg::object_flags::IoActive;
        return s;
    }
    case state::ItemKind::Link: {  // countdown (2 bytes), m_OldFlags, object flags
        const auto countdown = static_cast<std::int16_t>(v.size() >= 2 ? v[0] | (v[1] << 8) : 0);
        const std::uint32_t old = u32_at(v, 2);
        s.slots.push_back({{item.entry, lean::Field::Countdown}, {countdown, {}}});
        std::uint32_t mine = 0;
        for (const auto& [b, field] : lean::LinkFields) {
            s.slots.push_back({{item.entry, field}, bit(old, b)});
            mine |= b;
        }
        s.other = (static_cast<std::uint64_t>(old & ~mine) << 32) | u32_at(v, 6);
        return s;
    }
    case state::ItemKind::GraphBookkeeping: {
        const pg::Behavior* g = m.behavior(item.behavior);
        if (!g)
            return s;
        std::size_t pos = 0;
        s.slots.push_back({{item.entry, lean::Field::Delayed}, {0, at_positions(v, pos, g->links)}});
        s.slots.push_back({{item.entry, lean::Field::Stack}, {0, at_positions(v, pos, g->children)}});
        return s;
    }
    default:
        return std::nullopt;
    }
}

}  // namespace

std::optional<Replayer::Verdict> Replayer::judge(const Record& r, const RootState& rs, const std::vector<Bytes>& begin,
                                                 const std::optional<lean::Derived>& d) {
    Summary::Judged& j = s_.judged[r.root];
    if (!d) {
        ++j.not_derived;
        problem(where(r) + ": judge: its sub-graph Executes are not its branches' sub-graph calls");
        return std::nullopt;
    }
    ++j.executions;
    Verdict v;
    v.tier0 = d->tier0;
    v.path = d->path;
    const auto violation = [&](std::uint64_t& count, std::size_t item, std::string_view slot, const char* what) {
        ++count;
        ++v.violations;
        problem(where(r) + ": judge: item " + std::to_string(item) + " " + std::string(slot) + what);
    };
    std::set<lean::Slot> found;
    std::uint64_t may_changed = 0;
    for (std::size_t i = 0; i < rs.items.size() && i < begin.size() && i < rs.expected.size(); ++i) {
        const Bytes& before = begin[i];
        const Bytes& after = rs.expected[i];
        if (before.empty() || after.empty())
            continue;  // no state there
        const std::optional<ItemSlots> b = slots_of(vm_.module, rs.items[i], before);
        if (!b) {  // a parameter: "may" when a local call may change it, else rest
            const bool may = std::binary_search(d->params.begin(), d->params.end(), rs.items[i].entry,
                                                [](pg::Ref x, pg::Ref y) { return x.index < y.index; });
            const bool changed = before != after;
            (may ? j.params_may : j.params_rest) += 1;
            j.params_may_changed += may && changed ? 1 : 0;
            if (changed && !may)
                violation(j.params_rest_changed, i, "parameter", ": changed, outside every local call's reach");
            continue;
        }
        const std::optional<ItemSlots> a = slots_of(vm_.module, rs.items[i], after);
        for (std::size_t k = 0; k < b->slots.size(); ++k) {
            const lean::Slot& slot = b->slots[k].first;
            const lean::SlotValue& end = a->slots[k].second;
            const bool changed = b->slots[k].second != end;
            const std::string_view name = lean::FieldNames[static_cast<std::size_t>(slot.field)];
            if (const auto it = d->exact.find(slot); it != d->exact.end()) {
                ++v.exact;
                found.insert(slot);
                if (it->second != end)
                    violation(j.exact_wrong, i, name, ": derived exact, the record ends otherwise");
            } else if (d->may.count(slot) != 0) {
                ++v.may;
                found.insert(slot);
                may_changed += changed ? 1 : 0;
            } else {
                ++v.rest;
                if (changed)
                    violation(j.rest_changed, i, name, ": rest, the record changes it");
            }
        }
        if (!b->other)
            continue;
        ++v.rest;
        if (b->other != a->other)
            violation(j.rest_changed, i, "other state bits", ": rest, the record changes them");
    }
    const std::uint64_t outside = d->exact.size() + d->may.size() - found.size();
    v.violations += outside;
    if (outside > 0)
        problem(where(r) + ": judge: " + std::to_string(outside) + " derived slots are not in the root's mirror");
    j.exact += v.exact;
    j.may += v.may;
    j.may_changed += may_changed;
    j.rest += v.rest;
    j.outside += outside;
    j.tier0 += v.tier0;
    j.path += v.path;
    ++j.sizes[{v.exact, v.may, v.rest}];
    return v;
}

}  // namespace reck2::oracle
