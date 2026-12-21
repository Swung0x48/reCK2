// The derived change (docs/spec/lean-code.md section 13; derive.hpp).

#include "reck2/lean/derive.hpp"

#include <algorithm>

#include "reck2/lean/signature.hpp"

namespace reck2::lean {

namespace {

void make_may(Derived& d, const Slot& s) {
    d.exact.erase(s);
    d.may.insert(s);
}

// One graph Execute's branch, its sub-graph calls replaced by their branches.
bool walk(const Ran& r, const program::Module& m, const value::Values& values, Derived& d) {
    d.tier0 += r.leaf->generic;
    d.path += r.leaf->path;
    d.path.reads += r.missed;
    std::size_t sub = 0;
    for (const Event& e : r.leaf->events) {
        switch (e.kind) {
        case Event::Kind::Write:
            d.may.erase(e.slot);
            d.exact[e.slot] = e.value;
            break;
        case Event::Kind::Test:
            if (d.may.erase(e.slot) != 0)
                d.exact[e.slot] = e.value;
            break;
        case Event::Kind::Call: {
            // What a local call may change is the signature's reach (section
            // 11): its own bits, and of its entries the IOs as slots, the
            // parameters as items.
            const program::BehaviorId block = m.as_behavior(e.slot.entry);
            for (const auto& [bit, field] : FlagFields)
                if ((OwnFlagBits & bit) != 0)
                    make_may(d, {block, field});
            for (const program::Ref entry : reach(m, values, block).entries) {
                if (m.kind(entry) == program::Kind::Io)
                    make_may(d, {entry, Field::Io});
                else
                    d.params.push_back(entry);
            }
            break;
        }
        case Event::Kind::Graph:
            if (sub == r.subs.size() || !walk(r.subs[sub++], m, values, d))
                return false;
            break;
        }
    }
    return sub == r.subs.size();
}

}  // namespace

std::optional<Derived> derive(const Ran& ran, const program::Module& m, const value::Values& values) {
    Derived d;
    if (!walk(ran, m, values, d))
        return std::nullopt;
    std::sort(d.params.begin(), d.params.end(), [](program::Ref a, program::Ref b) { return a.index < b.index; });
    d.params.erase(std::unique(d.params.begin(), d.params.end()), d.params.end());
    return d;
}

}  // namespace reck2::lean
