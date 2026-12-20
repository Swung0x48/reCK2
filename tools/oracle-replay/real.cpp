// The real kernels in the replay (docs/impl/n1-handles.md H4). real_gate
// decides from the structure and the state in the store, never from the call
// line, whether a call may run its block's real kernel; call_real runs it and
// compares what it changed with the record (the plan's rule for every claim
// checked against real data: the state before and after the call, the
// difference must equal the record).

#include <cstddef>
#include <iterator>
#include <map>
#include <optional>
#include <string>

#include "reck2/program/flags.hpp"
#include "replayer.hpp"

namespace reck2::oracle {

namespace pg = reck2::program;

namespace {

struct GateText {
    Gate gate;
    const char* text;
};

constexpr GateText GateTexts[] = {
    {Gate::FunctionNotPrototype, "function not the prototype's"},
    {Gate::SourceOtherRoot, "source in another root's walk"},
    {Gate::SourceUntraced, "source outside every walk"},
    {Gate::SourceOperation, "source an operation output"},
    {Gate::SourceOpaque, "source of an opaque type"},
    {Gate::SourceSize, "source not of the input's type size"},
};
static_assert(std::size(GateTexts) == static_cast<std::size_t>(Gate::Count));

}  // namespace

const char* gate_name(Gate g) {
    for (const GateText& t : GateTexts)
        if (t.gate == g)
            return t.text;
    return "?";
}

// An entry the executing root's walk does not have: the store does not hold
// this record's state of it. In another live root's walk the store holds that
// root's state as its last record left it, and learns a write made since only
// from that root's next x lines, so the value may be stale; outside every
// walk the trace records no state of it at all. Entries of the walk stay
// live while the root is installed (the root holds them), so the entry number
// names them.
std::optional<Gate> Replayer::outside(pg::Ref entry) const {
    if (entry.index < root_->in_walk.size() && root_->in_walk[entry.index])
        return std::nullopt;
    const std::optional<std::uint32_t> id = object_id_of(vm_.module, entry);
    const auto held = id ? holding_.find(*id) : holding_.end();
    return held != holding_.end() && held->second.walk > 0 ? Gate::SourceOtherRoot : Gate::SourceUntraced;
}

// real_gate: whether a call of `block`, whose prototype has a real kernel, may
// run it; the first reason in the order of Gate when it may not. Every input
// parameter counts, read or not: the parameter itself, each one of its shared
// chain (CKParameterIn::GetRealSource) and its real source must be entries of
// the executing root's walk; the source must not be an operation output (no
// operation runs here yet, H8), not of an opaque type (the trace keeps only its
// length), and its value, when it has one, must be the size of the input
// parameter's type (the type line's DefaultSize; a block copies the value into
// a variable of that size, CKBehavior::GetInputParameterValue takes no size).
// An input without a real source passes: CK reads nothing there.
std::optional<Gate> Replayer::real_gate(const pg::Behavior& block) {
    const pg::Module& m = vm_.module;
    if (block.function.host != 0 || !(block.function.prototype == block.prototype))
        return Gate::FunctionNotPrototype;
    for (const pg::ParamInId in : block.input_params) {
        const pg::ParamIn* p = m.param_in(in);
        if (!p)
            continue;
        pg::Ref at = in;
        for (std::uint32_t steps = 0; p && steps <= m.entry_count(); ++steps) {
            if (const std::optional<Gate> g = outside(at))
                return g;
            if (!p->is_shared())
                break;
            at = p->source;
            p = m.param_in(m.as_param_in(at));
        }
        const pg::ParamId source = vm_.interp.values().real_source(in);
        const pg::Param* q = m.param(source);
        if (!q)
            continue;
        if (const std::optional<Gate> g = outside(source))
            return g;
        if (q->cls == pg::ParamClass::Out && (q->object_flags & pg::object_flags::ParamOutParamOp) != 0)
            return Gate::SourceOperation;
        if (const auto t = types_.find({q->type.d1, q->type.d2}); t != types_.end() && t->second.opaque)
            return Gate::SourceOpaque;
        const pg::Guid want = m.param_in(in)->type;
        const auto t = types_.find({want.d1, want.d2});
        const auto value = vm_.store.value(source);
        if (value && !value->empty() && (t == types_.end() || value->size() != t->second.size))
            return Gate::SourceSize;
    }
    return std::nullopt;
}

// A call of a prototype with a real kernel: nullopt when it keeps the replay
// kernel (no real kernel, or real_gate says no; counted), else the real
// kernel runs between two mirrors of the root. The items whose value changed
// must be exactly the call's c lines, with their values, and the return value
// the call's. A call that differs is counted and listed (the first reason),
// then the state the record gives is put back, so that one wrong call leads
// to no others, and the record's return value goes to the scheduler.
std::optional<std::int32_t> Replayer::call_real(interp::BlockContext& ctx, const Call& c) {
    const pg::Module& m = vm_.module;
    const pg::Behavior* b = m.behavior(ctx.block());
    const pg::Prototype* proto = b ? m.prototype(b->prototype) : nullptr;
    const std::vector<RealKernel>& kernels = real_.kernels();
    std::size_t k = 0;
    while (k < kernels.size() && !(proto && kernels[k].guid == proto->guid && kernels[k].version == proto->version))
        ++k;
    if (k == kernels.size()) {
        ++s_.real_not_listed;
        return std::nullopt;
    }
    Summary::Real& stats = s_.real[k];
    ++stats.calls;
    if (const std::optional<Gate> g = real_gate(*b)) {
        ++stats.gated[static_cast<std::size_t>(*g)];
        return std::nullopt;
    }
    ++stats.run;

    const RootState& rs = *root_;
    const std::optional<std::vector<state::Item>> before = state::mirror(m, vm_.store, rs.root);
    const std::int32_t ret = kernels[k].fn(ctx);
    const std::optional<std::vector<state::Item>> after = state::mirror(m, vm_.store, rs.root);

    std::map<std::size_t, const Bytes*> want;  // item -> the record's value after the call
    for (const Change& ch : c.changes)
        want[ch.item] = &ch.value;
    std::string first;
    const auto differ = [&first](const std::string& what) {
        if (first.empty())
            first = what;
    };
    if (!before || !after || before->size() != after->size()) {
        differ("no mirror around the call");
    } else {
        for (std::size_t i = 0; i < after->size(); ++i) {
            const bool changed = (*after)[i].value != (*before)[i].value;
            const auto w = want.find(i);
            if (!changed && w == want.end())
                continue;
            const Bytes have = as_file_value(rs, i, (*after)[i].value);
            if (changed && w != want.end() && have == *w->second)
                continue;
            differ("item " + std::to_string(i) + " (kind " + std::to_string(rs.kinds[i]) + ") becomes " +
                   (changed ? hex_text(have) : std::string("nothing new")) + ", the record " +
                   (w != want.end() ? hex_text(*w->second) : std::string("leaves it")));
        }
        if (!want.empty() && want.rbegin()->first >= after->size())
            differ("the record changes item " + std::to_string(want.rbegin()->first) + ", outside the mirror");
    }
    if (ret != c.ret)
        differ("returns " + std::to_string(ret) + ", the record " + std::to_string(c.ret));
    if (first.empty()) {
        ++stats.same;
        return ret;
    }

    ++s_.diff_real;
    real_differs_ = true;
    difference(where(*rec_) + ": real call " + std::to_string(cursor_) + " (\"" + kernels[k].name + "\"): " + first);
    if (before && after && before->size() == after->size()) {
        for (std::size_t i = 0; i < after->size(); ++i)
            if ((*after)[i].value != (*before)[i].value)
                load(rs, i, as_file_value(rs, i, (*before)[i].value));
    }
    for (const Change& ch : c.changes)
        load(rs, ch.item, ch.value);
    return c.ret;
}

}  // namespace reck2::oracle
