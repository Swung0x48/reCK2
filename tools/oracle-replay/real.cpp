// The real kernels in the replay (docs/impl/n1-handles.md H4 to H9). real_gate
// decides from the structure, the state in the store and the call's input
// lines (dt, s, msg; H9), never from its result (ret, c lines), whether a
// call may run its block's real kernel; call_real runs it and compares what
// it changed with the record (the plan's rule for every claim checked
// against real data: the state before and after the call, the difference
// must equal the record).

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <utility>

#include "reck2/program/flags.hpp"
#include "reck2/state/store.hpp"
#include "reck2/value/values.hpp"
#include "replayer.hpp"

namespace reck2::oracle {

namespace pg = reck2::program;

namespace {

constexpr const char* GateTexts[] = {
    "function not listed",
    "own state lost",
    "no frame time",
    "no messages",
    "source in another root's walk",
    "source outside every walk",
    "an operation's rule",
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

// The values a call's s lines give (oracle-trace.md 4.2, H9) that the replay
// can use, loaded into the store before the call; the store's values before
// them are returned, so that the caller puts them back after the call (the
// store follows a root's state only between that root's records, so a
// call-time value left in another root's entry would show at that root's
// next start as a change no x line explains).
//
// A value is used for an entry of the call's Reach outside the executing
// root's walk: in another live root's walk, an input parameter, or an output
// or local parameter whose type is not opaque and that is not an operation's
// output (the read evaluates the operation; the line gives the value before
// it); outside every walk, only such an output or local parameter (a
// floating input parameter's own source is not known). The X line of a
// floating output parameter does not say who owns it: one that is in fact an
// operation's output would give its pre-call value here, and the call would
// then differ from its record rather than pass unseen. A value the store
// refuses is a reader problem.
std::vector<std::pair<state::ItemRef, Bytes>> Replayer::load_reads(const Reach& reach, const Call& c) {
    const pg::Module& m = vm_.module;
    std::vector<pg::Ref> entries(reach.chain.begin(), reach.chain.end());
    for (const auto& [in, source] : reach.sources)
        entries.push_back(source);
    std::vector<std::pair<state::ItemRef, Bytes>> before;
    for (const pg::Ref e : entries) {
        const std::optional<Gate> where = outside(e);
        const std::optional<std::uint32_t> id = object_id_of(m, e);
        if (!where || !id ||
            std::any_of(before.begin(), before.end(), [e](const auto& b) { return b.first.entry == e; }))
            continue;
        const auto read = std::find_if(c.reads.begin(), c.reads.end(), [&id](const Read& r) { return r.id == *id; });
        if (read == c.reads.end())
            continue;
        const pg::Param* q = m.param(m.as_param(e));  // an output or local parameter; null for an input parameter
        if (q) {
            const auto type = types_.find({q->type.d1, q->type.d2});
            if ((type != types_.end() && type->second.opaque) || (q->object_flags & pg::object_flags::ParamOutParamOp))
                continue;
        } else if (where == Gate::SourceUntraced) {
            continue;
        }
        const state::ItemRef item{q ? (q->cls == pg::ParamClass::Out ? state::ItemKind::OutputParam
                                                                     : state::ItemKind::LocalParam)
                                    : state::ItemKind::InputParam,
                                  e, {}};
        Bytes old = state::item_value(m, vm_.store, item);
        if (!state::load_item(m, vm_.store, item, read->value)) {
            problem("s line of object " + std::to_string(*id) + " in the record ending at line " +
                    std::to_string(lineno_) + ": the store refuses its value");
            continue;
        }
        before.emplace_back(item, std::move(old));
    }
    return before;
}

// The values load_reads replaced, back into the store, except into `kept`:
// after a real call, the entries it may have written (its Reach's writes),
// which the comparison after the call covers; after a gated call nothing.
void Replayer::put_back_reads(const std::vector<std::pair<state::ItemRef, Bytes>>& reads,
                              const std::vector<pg::ParamId>& kept) {
    for (const auto& [item, old] : reads)
        if (std::find(kept.begin(), kept.end(), item.entry) == kept.end())
            state::load_item(vm_.module, vm_.store, item, old);
}

// What a call of `block` reaches: each input parameter, the shared chain
// CKParameterIn::GetRealSource walks from it and its real source; and what it
// may write, its output and local parameters and every parameter their
// destination chains reach (CKParameterOut::DataChanged copies into each
// destination, and an output destination passes it on), each once. A real
// source that is an operation output is evaluated when the block reads it
// (CKParameterOut::GetReadDataPtr with update): the operation writes its
// output, and its function reads its own two inputs the same way (CK's
// operation functions read GetRealSource()->GetReadDataPtr(TRUE)), so the
// reach goes on through them.
Reach Replayer::reach(const pg::Behavior& block) const {
    const pg::Module& m = vm_.module;
    Reach r;
    std::vector<pg::ParamInId> inputs(block.input_params.begin(), block.input_params.end());
    std::vector<pg::OperationId> ops;
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        const pg::ParamInId in = inputs[i];
        const pg::ParamIn* p = m.param_in(in);
        pg::Ref at = in;
        for (std::uint32_t steps = 0; p && steps <= m.entry_count(); ++steps) {
            r.chain.push_back(at);
            if (!p->is_shared())
                break;
            at = p->source;
            p = m.param_in(m.as_param_in(at));
        }
        const pg::ParamId source = vm_.interp.values().real_source(in);
        const pg::Param* q = m.param(source);
        if (!q)
            continue;
        r.sources.emplace_back(in, source);
        const pg::OperationId op = m.as_operation(q->owner);
        if ((q->object_flags & pg::object_flags::ParamOutParamOp) == 0 || !m.operation(op) ||
            std::find(ops.begin(), ops.end(), op) != ops.end())
            continue;
        ops.push_back(op);
        r.writes.push_back(source);
        for (const pg::ParamInId next : {m.operation(op)->in1, m.operation(op)->in2})
            if (m.param_in(next))
                inputs.push_back(next);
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
// its own state, if its row keeps one, must still be kept (mark_own). What
// else its row says it reads must be in the record (H9): the frame time, the
// owner's last frame messages (for the block's own owner). Of what it
// reaches (Reach, operations included): every input parameter, each one of
// its shared chain and its real source must be an entry of the executing
// root's walk, or one whose call-time value the call's s lines gave
// (`loaded`, load_reads); an operation whose output is a source and that is
// bound to a function RealOperations lists must meet that function's rule
// (reck2::ck::RealOperation::ready). Of what it reads and may write: no
// opaque type (the trace keeps only its length), every type registered (an
// unregistered one has a NULL m_ParamType; this build registers CK's own
// types and some of the render engine's classes), every value the size of
// its type when the type has a fixed size (no CKPARAMETERTYPE_VARIABLESIZE),
// a source's value also the size of its input parameter's type. Then the
// block's own rule and that of the function it has (RealBlock::ready,
// NamedFunction::ready): what its code takes for granted.
std::optional<Gate> Replayer::real_gate(pg::BehaviorId id, const pg::Behavior& block, const RealKernel& kernel,
                                        const RealFunction& function, const Reach& reach, const Call& c,
                                        const std::vector<pg::Ref>& loaded_reads) {
    const pg::Module& m = vm_.module;
    if (!function.fn)
        return Gate::FunctionNotListed;
    if (const Loaded* l = loaded(id); l && l->lost)
        return Gate::OwnStateLost;
    if ((kernel.needs & NeedsFrameTime) && !rec_->dt)
        return Gate::NoFrameTime;
    if ((kernel.needs & NeedsLastFrameMessages) && (!c.messages || c.messages->owner != block.owner_object))
        return Gate::NoMessages;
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

    const auto away = [this, &loaded_reads](pg::Ref e) -> std::optional<Gate> {
        if (std::find(loaded_reads.begin(), loaded_reads.end(), e) != loaded_reads.end())
            return std::nullopt;
        return outside(e);
    };
    for (const pg::Ref at : reach.chain)
        if (const std::optional<Gate> g = away(at))
            note(*g);
    for (const pg::ParamInId in : block.input_params)
        if (const pg::ParamIn* p = m.param_in(in); p && !vm_.types.type(p->type))
            note(Gate::TypeUnregistered);
    for (const auto& [in, source] : reach.sources) {
        const pg::Param& q = *m.param(source);
        if (const std::optional<Gate> g = away(source))
            note(*g);
        if (const pg::Operation* o = m.operation(m.as_operation(q.owner));
            o && q.cls == pg::ParamClass::Out && (q.object_flags & pg::object_flags::ParamOutParamOp) != 0) {
            const state::OperationState* bound = vm_.store.operation(m.as_operation(q.owner));
            const RealOperation f = real_.operation(bound ? bound->function : 0);
            if (f.ready && !f.ready(vm_, o->out, bound->swapped ? o->in2 : o->in1, bound->swapped ? o->in1 : o->in2))
                note(Gate::OperationRule);
        }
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
    // The call-time values first, so that the gate and the block's rule see
    // what the call reads; put back after the call, or at once when it stays
    // on the replay kernel.
    const std::vector<std::pair<state::ItemRef, Bytes>> reads = load_reads(r, c);
    std::vector<pg::Ref> read_entries;
    for (const auto& [item, old] : reads)
        read_entries.push_back(item.entry);
    if (const std::optional<Gate> g = real_gate(id, *b, kernels[k], function, r, c, read_entries)) {
        ++stats.gated[static_cast<std::size_t>(*g)];
        put_back_reads(reads, {});
        return std::nullopt;
    }
    for (const auto& [item, old] : reads) {
        if (outside(item.entry) == Gate::SourceUntraced)
            ++s_.reads_untraced;
        else if (old == state::item_value(m, vm_.store, item))
            ++s_.reads_other_root_same;
        else
            ++s_.reads_other_root_differ;
    }
    if (kernels[k].needs & NeedsLastFrameMessages) {
        real_.set_last_frame_messages(c.messages->owner, c.messages->types);
        ++s_.messages_given;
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
    playing_ = &c;
    const std::int32_t ret = function.fn(ctx);
    playing_ = nullptr;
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
        if (std::binary_search(items.begin(), items.end(), ch.item))
            continue;
        differ("the record changes item " + std::to_string(ch.item) + ", which the call cannot reach");
        if (ch.item < rs.items.size() && rs.items[ch.item].kind == state::ItemKind::OperationOutput)
            ++s_.op_changes_unexplained;
    }
    std::uint64_t propagated = 0;
    std::uint64_t explained = 0;  // operation outputs (kind 6) changed as the record
    std::uint64_t explained_real = 0;  // ... by a function RealOperations lists
    std::uint64_t unexplained = 0;
    for (std::size_t n = 0; n < items.size(); ++n) {
        const std::uint32_t i = items[n];
        // As the file writes them: the bytes of the block's own opaque state
        // (mark_own) may change while its length stays.
        const Bytes have = as_file_value(rs, i, after[n]);
        const bool changed = have != as_file_value(rs, i, before[n]);
        const auto w = want.find(i);
        const bool operation_output = rs.items[i].kind == state::ItemKind::OperationOutput;
        if (!changed && w == want.end())
            continue;
        if (changed && w != want.end() && have == *w->second) {
            if (operation_output) {
                ++explained;
                if (!real_.operation(bound_function(m.as_param(rs.items[i].entry))).name.empty())
                    ++explained_real;
            } else if (std::find(own.begin(), own.end(), rs.items[i].entry) == own.end())
                ++propagated;
            continue;
        }
        if (operation_output && w != want.end())
            ++unexplained;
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
    s_.op_changes_explained += explained;
    s_.op_changes_real += explained_real;
    s_.op_changes_unexplained += unexplained;
    if (first.empty()) {
        ++stats.same;
        ++named.second;
        s_.propagated_items += propagated;
        s_.outside_other_root += other_root;
        s_.outside_untraced += untraced;
        put_back_reads(reads, r.writes);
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
    put_back_reads(reads, r.writes);
    return c.ret;
}

// Parameter operations (n1-handles.md H8). CK binds an operation's function
// when it loads the graph (CKBehavior::HierarchyPostLoad calls
// CKParameterOperation::Update) and in Reconstruct, never later; every
// operation of a structure block is bound the same way when its entry first
// appears (Values::bind, with the operation library's functions in the
// registry in a build with the handle layer), and keeps that binding
// through later structure blocks. An operation bound to a function
// RealOperations lists keeps it, as does one bound to none (DoOperation then
// copies In1's source, which the value module does; in a build without the
// handle layer the registry has no operation function, so every operation is
// bound to none, and no real call evaluates one there). Any other is bound to
// the playback operation function instead (play_operation): the library's
// world and random operations. Operations met again with another GUID or
// other types are counted and keep their binding (CK keeps it too after a
// SetType; a Reconstruct would bind again).
void Replayer::bind_operations(const Installed& got) {
    const pg::Module& m = vm_.module;
    const auto reported = [this, &m](pg::Ref e) -> std::uint64_t {
        pg::Guid g = value::GuidNone;
        if (const pg::ParamIn* p = m.param_in(m.as_param_in(e)))
            g = vm_.types.reported(p->type);
        else if (const pg::Param* q = m.param(m.as_param(e)))
            g = vm_.types.reported(q->type);
        return (std::uint64_t{g.d1} << 32) | g.d2;
    };
    for (const pg::Ref e : got.entries) {
        const pg::OperationId id = m.as_operation(e);
        const pg::Operation* o = m.operation(id);
        if (!o)
            continue;
        const OperationKey key{(std::uint64_t{o->operation.d1} << 32) | o->operation.d2, reported(o->out),
                               reported(o->in1), reported(o->in2)};
        const auto [at, fresh] = bound_.emplace(std::make_pair(e.index, e.generation), key);
        if (!fresh) {
            if (at->second != key)
                ++s_.ops_changed;
            continue;
        }
        vm_.interp.values().bind(id);
        state::OperationState& bound = *vm_.store.operation(id);
        const RealOperation f = real_.operation(bound.function);
        if (!bound.function) {
            ++s_.ops_none;
        } else if (!f.name.empty()) {
            ++s_.ops_real[f.name];
        } else {
            if (!playback_)
                playback_ = vm_.types.add_function(
                    [this](value::Values& v, pg::ParamId out, pg::ParamInId in1, pg::ParamInId in2) {
                        play_operation(v, out, in1, in2);
                    });
            bound.function = playback_;
            ++s_.ops_played;
        }
    }
}

// The function the operation that owns `out` is bound to; 0 for none.
std::uint32_t Replayer::bound_function(pg::ParamId out) const {
    const pg::Param* q = vm_.module.param(out);
    const state::OperationState* s = q ? vm_.store.operation(vm_.module.as_operation(q->owner)) : nullptr;
    return s ? s->function : 0;
}

// The playback operation function: it reads its two inputs with update, as
// CK's operation functions do (so an operation feeding one of them is
// evaluated in turn), then, inside a real call, writes the value the call's c
// line gives its output; without such a line the output keeps its value (CK
// computed the one it had). Values::evaluate then propagates it. The record
// gives only the output's last value in the call: an operation evaluated
// twice in one call with different values reads the last one both times.
void Replayer::play_operation(value::Values& v, pg::ParamId out, pg::ParamInId in1, pg::ParamInId in2) {
    if (in1)
        v.read(in1);
    if (in2)
        v.read(in2);
    if (!playing_ || !out || out.index >= root_->items_of.size())
        return;
    ++s_.op_evaluations;
    for (const std::uint32_t item : root_->items_of[out.index])
        for (const Change& ch : playing_->changes)
            if (ch.item == item)
                load(*root_, item, ch.value);
}

}  // namespace reck2::oracle
