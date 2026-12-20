// The real kernels in the replay (docs/impl/n1-handles.md H4 to H7). real_gate
// decides from the structure and the state in the store, never from the call
// line, whether a call may run its block's real kernel; call_real runs it and
// compares what it changed with the record (the plan's rule for every claim
// checked against real data: the state before and after the call, the
// difference must equal the record).

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <utility>

#include "reck2/program/flags.hpp"
#include "replayer.hpp"

namespace reck2::oracle {

namespace pg = reck2::program;

namespace {

constexpr const char* GateTexts[] = {
    "function not listed",
    "own state lost",
    "source in another root's walk",
    "source outside every walk",
    "source an operation output",
    "opaque type",
    "type not registered",
    "size not the type's",
    "the block's rule",
};
static_assert(std::size(GateTexts) == static_cast<std::size_t>(Gate::Count));

constexpr std::uint32_t VariableSize = 0x1;  // CKPARAMETERTYPE_VARIABLESIZE

}  // namespace

const char* gate_name(Gate g) {
    return GateTexts[static_cast<std::size_t>(g)];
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

// What a call of `block` reaches: each input parameter, the shared chain
// CKParameterIn::GetRealSource walks from it and its real source; and what it
// may write, its output and local parameters and every parameter their
// destination chains reach (CKParameterOut::DataChanged copies into each
// destination, and an output destination passes it on), each once.
Reach Replayer::reach(const pg::Behavior& block) const {
    const pg::Module& m = vm_.module;
    Reach r;
    for (const pg::ParamInId in : block.input_params) {
        const pg::ParamIn* p = m.param_in(in);
        pg::Ref at = in;
        for (std::uint32_t steps = 0; p && steps <= m.entry_count(); ++steps) {
            r.chain.push_back(at);
            if (!p->is_shared())
                break;
            at = p->source;
            p = m.param_in(m.as_param_in(at));
        }
        if (const pg::ParamId source = vm_.interp.values().real_source(in); m.param(source))
            r.sources.emplace_back(in, source);
    }
    for (const pg::ParamId p : block.output_params)
        if (m.param(p))
            r.writes.push_back(p);
    for (const pg::ParamId p : block.local_params)
        if (m.param(p))
            r.writes.push_back(p);
    for (std::size_t i = 0; i < r.writes.size(); ++i)
        for (const pg::ParamId d : m.param(r.writes[i])->destinations)
            if (m.param(d) && std::find(r.writes.begin(), r.writes.end(), d) == r.writes.end())
                r.writes.push_back(d);
    return r;
}

// real_gate: whether a call of `block`, whose prototype has a real kernel, may
// run it; when it may not, the first reason in the order of Gate among all
// that hold. The block's function must be one its row runs (`function`: the
// prototype's, or one the row lists, which a callback may give it, H7), and
// its own state, if its row keeps one, must still be kept (mark_own). Of
// what it reaches (Reach): every input parameter, each one of
// its shared chain and its real source must be an entry of the executing
// root's walk; a source must not be an operation output (no operation runs
// here yet, H8). Of what it reads and may write: no opaque type (the trace
// keeps only its length), every type registered (an unregistered one has a
// NULL m_ParamType, and CK's own types are all this build registers), every
// value the size of its type when the type has a fixed size (no
// CKPARAMETERTYPE_VARIABLESIZE), a source's value also the size of its input
// parameter's type. Then the block's own rule and that of the function it
// has (RealBlock::ready, NamedFunction::ready): what its code takes for
// granted.
std::optional<Gate> Replayer::real_gate(pg::BehaviorId id, const pg::Behavior& block, const RealKernel& kernel,
                                        const RealFunction& function, const Reach& reach) {
    const pg::Module& m = vm_.module;
    if (!function.fn)
        return Gate::FunctionNotListed;
    if (const Loaded* l = loaded(id); l && l->lost)
        return Gate::OwnStateLost;
    std::optional<Gate> first;
    const auto note = [&first](Gate g) {
        if (!first || g < *first)
            first = g;
    };
    const auto opaque = [this](pg::Guid type) {
        const auto t = types_.find({type.d1, type.d2});
        return t != types_.end() && t->second.opaque;
    };
    const auto sized = [this](pg::Guid type, std::size_t size) {
        const value::TypeDesc* t = vm_.types.type(type);
        return !t || (t->flags & VariableSize) != 0 || size == t->default_size;
    };
    const auto value_size = [this](pg::ParamId p) -> std::optional<std::size_t> {
        const auto v = vm_.store.value(p);
        return v && !v->empty() ? std::optional<std::size_t>(v->size()) : std::nullopt;
    };

    for (const pg::Ref at : reach.chain)
        if (const std::optional<Gate> g = outside(at))
            note(*g);
    for (const pg::ParamInId in : block.input_params)
        if (const pg::ParamIn* p = m.param_in(in); p && !vm_.types.type(p->type))
            note(Gate::TypeUnregistered);
    for (const auto& [in, source] : reach.sources) {
        const pg::Param& q = *m.param(source);
        if (const std::optional<Gate> g = outside(source))
            note(*g);
        if (q.cls == pg::ParamClass::Out && (q.object_flags & pg::object_flags::ParamOutParamOp) != 0)
            note(Gate::SourceOperation);
        if (opaque(q.type))
            note(Gate::Opaque);
        if (!vm_.types.type(q.type))
            note(Gate::TypeUnregistered);
        if (const auto n = value_size(source); n && (!sized(q.type, *n) || !sized(m.param_in(in)->type, *n)))
            note(Gate::SizeMismatch);
    }
    for (const pg::ParamId w : reach.writes) {
        const pg::Param& q = *m.param(w);
        const bool own = kernel.own_state && std::find(block.local_params.begin(), block.local_params.end(), w) !=
                                                 block.local_params.end();  // its own state (mark_own), by length
        if (opaque(q.type) && !own)
            note(Gate::Opaque);
        if (!vm_.types.type(q.type))
            note(Gate::TypeUnregistered);
        if (const auto n = value_size(w); n && !sized(q.type, *n))
            note(Gate::SizeMismatch);
    }
    if (!first && ((kernel.ready && !kernel.ready(vm_, id)) || (function.ready && !function.ready(vm_, id))))
        note(Gate::BlockRule);
    return first;
}

// A call of a prototype with a real kernel: nullopt when it keeps the replay
// kernel (no real kernel, or real_gate says no; counted), else the real
// kernel runs. Before and after it the replay takes the state of every item
// the call can change (those of the block itself, its IOs and parameters, and
// of what it may write, in the root's walk) and of the parameters it may
// write outside the walk, and checks the handles of everything it reaches
// against their entries. The items whose value changed must be exactly the
// call's c lines, with their values, the return value the call's, and the
// handles must agree. Items the call cannot reach are not looked at per call:
// the whole mirror at the end of the record covers them. A call that differs
// is counted and listed (the first reason), then the state the record gives
// is put back (the items, and the parameters outside the walk the call
// wrote), so that one wrong call leads to no others, and the record's return
// value goes to the scheduler.
std::optional<std::int32_t> Replayer::call_real(interp::BlockContext& ctx, const Call& c) {
    const pg::Module& m = vm_.module;
    const pg::BehaviorId id = ctx.block();
    const pg::Behavior* b = m.behavior(id);
    const std::optional<std::size_t> row = b ? row_of(*b) : std::nullopt;
    if (!row) {
        ++s_.real_not_listed;
        return std::nullopt;
    }
    const std::size_t k = *row;
    const std::vector<RealKernel>& kernels = real_.kernels();
    Summary::Real& stats = s_.real[k];
    ++stats.calls;
    const Reach r = reach(*b);
    const RealFunction function = real_.function(k, b->function);
    if (const std::optional<Gate> g = real_gate(id, *b, kernels[k], function, r)) {
        ++stats.gated[static_cast<std::size_t>(*g)];
        return std::nullopt;
    }
    ++stats.run;
    auto& named = stats.functions[function.name];
    ++named.first;

    // The block's own entries; what can change (they and what it may write);
    // whose handles are checked (those and what it reads).
    std::vector<pg::Ref> own{id};
    own.insert(own.end(), b->inputs.begin(), b->inputs.end());
    own.insert(own.end(), b->outputs.begin(), b->outputs.end());
    own.insert(own.end(), b->input_params.begin(), b->input_params.end());
    own.insert(own.end(), b->output_params.begin(), b->output_params.end());
    own.insert(own.end(), b->local_params.begin(), b->local_params.end());
    std::vector<pg::Ref> changing = own;
    changing.insert(changing.end(), r.writes.begin(), r.writes.end());
    std::vector<pg::Ref> checked = changing;
    checked.insert(checked.end(), r.chain.begin(), r.chain.end());
    for (const auto& [in, source] : r.sources)
        checked.push_back(source);

    const RootState& rs = *root_;
    std::vector<std::uint32_t> items;
    for (const pg::Ref e : changing)
        if (e.index < rs.items_of.size() && rs.in_walk[e.index])
            items.insert(items.end(), rs.items_of[e.index].begin(), rs.items_of[e.index].end());
    std::sort(items.begin(), items.end());
    items.erase(std::unique(items.begin(), items.end()), items.end());
    std::vector<std::pair<pg::ParamId, Bytes>> kept;  // what it may write outside the walk, before the call
    for (const pg::ParamId w : r.writes) {
        if (!outside(w))
            continue;
        const auto v = vm_.store.value(w);
        kept.emplace_back(w, v ? Bytes(v->begin(), v->end()) : Bytes());
    }
    const auto values = [&] {
        std::vector<Bytes> v;
        for (const std::uint32_t i : items)
            v.push_back(state::item_value(m, vm_.store, rs.items[i]));
        return v;
    };

    const FieldCheck fields_before = real_.check_fields(checked);
    const std::vector<Bytes> before = values();
    const std::int32_t ret = function.fn(ctx);
    const std::vector<Bytes> after = values();
    const FieldCheck fields_after = real_.check_fields(checked);
    s_.field_checks += fields_before.checked + fields_after.checked;
    s_.field_differing += fields_before.differing + fields_after.differing;

    std::string first;
    const auto differ = [&first](const std::string& what) {
        if (first.empty())
            first = what;
    };
    if (fields_before.differing)
        differ("before the call a handle differs from its entry, " + fields_before.first);
    if (fields_after.differing)
        differ("after the call a handle differs from its entry, " + fields_after.first);
    std::map<std::size_t, const Bytes*> want;  // item -> the record's value after the call
    for (const Change& ch : c.changes) {
        want[ch.item] = &ch.value;
        if (!std::binary_search(items.begin(), items.end(), ch.item))
            differ("the record changes item " + std::to_string(ch.item) + ", which the call cannot reach");
    }
    std::uint64_t propagated = 0;
    for (std::size_t n = 0; n < items.size(); ++n) {
        const std::uint32_t i = items[n];
        // As the file writes them: the bytes of the block's own opaque state
        // (mark_own) may change while its length stays.
        const Bytes have = as_file_value(rs, i, after[n]);
        const bool changed = have != as_file_value(rs, i, before[n]);
        const auto w = want.find(i);
        if (!changed && w == want.end())
            continue;
        if (changed && w != want.end() && have == *w->second) {
            if (std::find(own.begin(), own.end(), rs.items[i].entry) == own.end())
                ++propagated;
            continue;
        }
        differ("item " + std::to_string(i) + " (kind " + std::to_string(rs.kinds[i]) + ") becomes " +
               (changed ? hex_text(have) : std::string("nothing new")) + ", the record " +
               (w != want.end() ? hex_text(*w->second) : std::string("leaves it")));
    }
    if (ret != c.ret)
        differ("returns " + std::to_string(ret) + ", the record " + std::to_string(c.ret));
    std::uint64_t other_root = 0;
    std::uint64_t untraced = 0;
    for (const auto& [w, value] : kept) {
        const auto now = vm_.store.value(w);
        if (now && std::equal(now->begin(), now->end(), value.begin(), value.end()))
            continue;
        ++(outside(w) == Gate::SourceOtherRoot ? other_root : untraced);
    }
    if (first.empty()) {
        ++stats.same;
        ++named.second;
        s_.propagated_items += propagated;
        s_.outside_other_root += other_root;
        s_.outside_untraced += untraced;
        return ret;
    }

    real_differs_ = true;
    difference(where(*rec_) + ": real call " + std::to_string(cursor_) + " (\"" + kernels[k].name + "\"): " + first);
    for (std::size_t n = 0; n < items.size(); ++n)
        if (after[n] != before[n])
            load(rs, items[n], as_file_value(rs, items[n], before[n]));
    for (const Change& ch : c.changes)
        load(rs, ch.item, ch.value);
    for (const auto& [w, value] : kept)
        vm_.store.set_value_raw(w, value);
    return c.ret;
}

}  // namespace reck2::oracle
