#include "replay.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "reck2/interp/interpreter.hpp"
#include "reck2/interp/kernel.hpp"
#include "reck2/lean/signature.hpp"
#include "reck2/program/flags.hpp"
#include "reck2/program/program.hpp"
#include "reck2/program/sort.hpp"
#include "reck2/reference/graph_interpreter.hpp"
#include "reck2/state/mirror.hpp"
#include "reck2/state/store.hpp"
#include "replayer.hpp"

namespace reck2::oracle {

namespace pg = reck2::program;

namespace {

// Mirror item kinds whose value is a parameter value (graph-bytecode.md 8.2).
bool is_value_kind(int kind) {
    return kind == 3 || kind == 4 || kind == 6;
}

// A frame time as the file writes it: the four bytes of the float.
bool frame_time(std::string_view s, std::uint32_t& bits) {
    Bytes b;
    if (!bytes(s, b) || b.size() != 4)
        return false;
    bits = u32_at(b, 0);
    return true;
}

// A line a newer exporter writes after a call line (H9: dt, s, msg), into
// that call; false when it is malformed.
bool read_call_input(const std::vector<std::string_view>& parts, Call& c) {
    const std::string_view tag = parts[0];
    if (tag == "dt") {
        std::uint32_t bits = 0;
        if (parts.size() != 2 || !frame_time(parts[1], bits))
            return false;
        c.dt = bits;
        return true;
    }
    if (tag == "s") {
        Read read;
        if (parts.size() != 3 || !dec(parts[1], read.id) || !bytes(parts[2], read.value))
            return false;
        c.reads.push_back(std::move(read));
        return true;
    }
    Messages msg;
    if (parts.size() != 3 || !dec(parts[1], msg.owner))
        return false;
    if (parts[2] != "-") {
        for (const std::string_view t : split(parts[2], ',')) {
            std::int32_t type = 0;
            if (!dec(t, type))
                return false;
            msg.types.push_back(type);
        }
    }
    c.messages = std::move(msg);
    return true;
}

}  // namespace

Replayer::Replayer(std::istream& in, Summary& s, std::size_t max_listed, RealKernels& real, const Options& options)
    : in_(in),
      s_(s),
      max_listed_(max_listed),
      real_(real),
      vm_(real.vm()),
      frames_(real.frames()),
      options_(options),
      kernel_([this](interp::BlockContext& ctx) { return timed_ ? timed_call(ctx) : on_call(ctx); }),
      hosts_{++vm_.last_host, ++vm_.last_host} {
    vm_.kernels.add_host(hosts_.replay, kernel_);
}

bool Replayer::next() {
    if (std::exchange(again_, false))
        return true;
    if (!std::getline(in_, line_))
        return false;
    ++lineno_;
    if (!line_.empty() && line_.back() == '\r')
        line_.pop_back();
    return true;
}

void Replayer::problem(const std::string& what) {
    ++s_.problem_count;
    if (s_.problems.size() < max_listed_)
        s_.problems.push_back("line " + std::to_string(lineno_) + ": " + what);
}

void Replayer::difference(const std::string& what) {
    if (s_.differences.size() < max_listed_)
        s_.differences.push_back(what);
}

std::string Replayer::where(const Record& r) const {
    return "root " + std::to_string(r.root) + " exec " + std::to_string(r.number) + " (seq " +
           std::to_string(r.seq) + ")";
}

// "mirror <n>", n "m <index> <kind> <value>" lines, "endmirror"; the current
// line is the "mirror" line.
bool Replayer::read_mirror(std::vector<MirrorItem>& out) {
    std::vector<std::string_view> head = split(line_, '\t');
    std::uint32_t n = 0;
    if (head.size() != 2 || head[0] != "mirror" || !dec(head[1], n)) {
        problem("expected a mirror line");
        return false;
    }
    out.assign(n, {});
    for (std::uint32_t i = 0; i < n; ++i) {
        std::uint32_t idx = 0;
        std::uint32_t kind = 0;
        if (!next()) {
            problem("the file ends inside a mirror");
            return false;
        }
        const std::vector<std::string_view> parts = split(line_, '\t');
        if (parts.size() != 4 || parts[0] != "m" || !dec(parts[1], idx) || idx != i || !dec(parts[2], kind) ||
            kind > 10 || !bytes(parts[3], out[i].value)) {
            problem("bad mirror item line");
            return false;
        }
        out[i].kind = static_cast<int>(kind);
    }
    if (!next() || line_ != "endmirror") {
        problem("missing endmirror");
        return false;
    }
    return true;
}

bool Replayer::read_record(const std::vector<std::string_view>& head, Record& r) {
    std::int64_t root = 0;
    Fields f = fields(head, 3);
    const std::string_view seq = f.get("seq");
    const std::string_view tick = f.get("tick");
    if (head.size() < 4 || !dec(head[1], root) || !dec(head[2], r.number) || !dec(seq, r.seq) ||
        !dec(tick, r.tick) || !f.ok) {
        problem("bad exec line");
        return false;
    }
    r.root = static_cast<int>(root);
    r.in = std::string(f.get("in"));
    if (const std::optional<std::string_view> dt = f.find("dt")) {
        std::uint32_t bits = 0;
        if (!frame_time(*dt, bits)) {
            problem("bad exec line");
            return false;
        }
        r.dt = bits;
    }
    while (next()) {
        const std::vector<std::string_view> parts = split(line_, '\t');
        const std::string_view tag = parts[0];
        if (tag == "struct") {
            r.has_struct = true;
            r.rewrite = parts.size() > 1 && parts[1] == "rewrite";
            while (next() && line_ != "endstruct")
                r.struct_lines.push_back(line_);
            if (!next() || !read_mirror(r.mirror))
                return false;
        } else if (tag == "x" || tag == "c" || tag == "p") {
            Change ch;
            if (parts.size() != 3 || !dec(parts[1], ch.item) || !bytes(parts[2], ch.value)) {
                problem("bad change line");
                return false;
            }
            if (tag == "x") {
                r.x.push_back(std::move(ch));
            } else if (tag == "p") {
                r.p.push_back(std::move(ch));
            } else if (r.calls.empty()) {
                problem("c line before any call");
                return false;
            } else {
                r.calls.back().changes.push_back(std::move(ch));
            }
        } else if (tag == "call") {
            Call c;
            Fields cf = fields(parts, 3);
            if (parts.size() < 4 || !dec(parts[2], c.block) || !hex_int(cf.get("ret"), c.ret)) {
                problem("bad call line");
                return false;
            }
            ++s_.calls;
            if (c.ret != 0 && c.ret != 1)
                ++s_.calls_other_ret;
            r.calls.push_back(std::move(c));
        } else if (tag == "dt" || tag == "s" || tag == "msg") {
            if (r.calls.empty() || !read_call_input(parts, r.calls.back())) {
                problem("bad " + std::string(tag) + " line, or one before any call");
                return false;
            }
        } else if (tag == "break") {
            r.broken = true;
        } else if (tag == "edited") {
            r.edited = true;
        } else if (tag == "end") {
            if (parts.size() == 2 && parts[1] == "-")
                r.end_dash = true;
            else if (parts.size() != 2 || !hex_int(parts[1], r.end_value))
                problem("bad end line");
            if (!r.end_dash && r.end_value != 0)
                ++s_.end_nonzero;
            return true;
        } else {
            problem("unexpected line inside a record: " + std::string(tag));
            return false;
        }
    }
    problem("the file ends inside a record");
    return false;
}

bool Replayer::apply(std::vector<Bytes>& state, const std::vector<Change>& lines) {
    for (const Change& ch : lines) {
        if (ch.item >= state.size()) {
            problem("item " + std::to_string(ch.item) + " out of range");
            return false;
        }
        state[ch.item] = ch.value;
    }
    return true;
}

// Loads one value as the file writes it. An opaque parameter's value is its
// state bits and length (oracle-trace.md 4.1): the store gets that many zero
// bytes, which as_file_value turns back into the same 8 bytes. A local of a
// block that keeps state the trace does not record (mark_own) is the
// exception: an opaque one is the block's own and is never loaded, and a
// value of any of them that differs from the store's means the block's state
// is no longer the one CK's matches (lose_own_state). Every load path comes
// here: the installs, the whole reload of a root, the start write-back, the
// replay kernel's c lines and the put-back after a real call.
bool Replayer::load(const RootState& rs, std::size_t item, std::span<const std::uint8_t> file_value) {
    if (item >= rs.items.size())
        return false;
    if (item < rs.own_of.size() && vm_.module.behavior(rs.own_of[item])) {
        const Bytes have = as_file_value(rs, item, state::item_value(vm_.module, vm_.store, rs.items[item]));
        if (!std::equal(have.begin(), have.end(), file_value.begin(), file_value.end()))
            lose_own_state(rs.own_of[item]);
        if (rs.opaque[item])
            return true;
    }
    if (rs.opaque[item] && !file_value.empty()) {
        if (file_value.size() != 8)
            return false;
        Bytes v(file_value.begin(), file_value.begin() + 4);
        v.resize(4 + u32_at(file_value, 4), 0);
        return state::load_item(vm_.module, vm_.store, rs.items[item], v);
    }
    return state::load_item(vm_.module, vm_.store, rs.items[item], file_value);
}

Bytes Replayer::as_file_value(const RootState& rs, std::size_t item, const Bytes& value) const {
    if (!rs.opaque[item] || value.size() < 4)
        return value;
    Bytes v(value.begin(), value.begin() + 4);
    const auto size = static_cast<std::uint32_t>(value.size() - 4);
    for (int i = 0; i < 4; ++i)
        v.push_back(static_cast<std::uint8_t>(size >> (8 * i)));
    return v;
}

Bytes Replayer::compared_value(const RootState& rs, std::size_t item, const Bytes& value) const {
    return options_.reference ? value : state::result_of(rs.items[item].kind, value);
}

// The limit a record ran with: the last max_iteration line written before it
// started. Such a line is written when the record that sees the new value
// starts, so it applies to every record with a higher seq than any record
// written before it (oracle-trace.md 3). A record already open at that point
// and written after it is the one case this misreads; neither trace has a
// second max_iteration line.
std::int32_t Replayer::limit_for(std::int64_t seq) {
    for (auto it = limits_.rbegin(); it != limits_.rend(); ++it)
        if (seq > it->first)
            return it->second;
    problem("a record before any max_iteration line; using the default");
    return interp::DefaultMaxIterations;
}

// A block call of an execution being timed (Summary::times): the whole of
// on_call, the replay's checks and loads with the kernel, counts as the call.
std::int32_t Replayer::timed_call(interp::BlockContext& ctx) {
    Times::Root& t = *timed_;
    const Clock::time_point start = Clock::now();
    const std::int32_t ret = on_call(ctx);
    t.calls_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
    ++t.calls;
    return ret;
}

// The replay kernel: the block must be the one the record's next call names;
// a call real_gate lets through runs its real kernel (call_real), any other
// writes that call's c lines and returns its return value.
std::int32_t Replayer::on_call(interp::BlockContext& ctx) {
    if (options_.log && rec_ && root_)
        log_point("call", ctx.block());
    if (diverged_ || !rec_ || !root_)
        return interp::block_result::Ok;
    const std::uint32_t num = ctx.block().index;
    const std::int32_t item = num < root_->flags_item.size() ? root_->flags_item[num] : -1;
    if (cursor_ >= rec_->calls.size()) {
        diverged_ = true;
        ++s_.diff_extra_calls;
        divergence_ = "a block call after the record's " + std::to_string(rec_->calls.size()) +
                      " calls: block item " + std::to_string(item);
        return interp::block_result::Ok;
    }
    const Call& c = rec_->calls[cursor_];
    if (c.block != item) {
        diverged_ = true;
        ++s_.diff_wrong_block;
        divergence_ = "call " + std::to_string(cursor_ + 1) + " runs block item " + std::to_string(item) +
                      ", the record has block item " + std::to_string(c.block);
        return interp::block_result::Ok;
    }
    ++cursor_;
    ++s_.calls_checked;
    check_signature(c, ctx.block());
    if (c.dt) {
        ++s_.call_times;
        vm_.interp.set_delta_time(std::bit_cast<float>(*c.dt));
    }
    const std::optional<std::int32_t> real = call_real(ctx, c);
    if (c.dt)
        vm_.interp.set_delta_time(std::bit_cast<float>(rec_->dt.value_or(0)));
    if (real)
        return *real;
    for (const Change& ch : c.changes) {
        if (!load(*root_, ch.item, ch.value)) {
            diverged_ = true;
            divergence_ = "call " + std::to_string(cursor_) + ": item " + std::to_string(ch.item) +
                          " cannot take the value of its c line";
            break;
        }
    }
    return c.ret;
}

// What the row says of the call's outcome (BlockRow::opens, asks_again)
// against the record: the outputs of the block that its c lines open.
void Replayer::check_opened(const Call& c, const pg::Behavior& block, const lean::BlockRow& row) {
    const auto open = [this](pg::IoId io) {
        const std::uint32_t* flags = vm_.store.io(io);
        return flags && (*flags & pg::object_flags::IoActive) != 0;
    };
    std::uint64_t active = 0;
    for (std::size_t i = 0; i < block.inputs.size() && i < 64; ++i)
        active |= std::uint64_t{open(block.inputs[i])} << i;
    const std::uint64_t may_open = lean::outputs_from(row, active);
    ++s_.outcomes;
    bool wrong = (c.ret & 1) != 0 && !lean::asks_again(row);
    for (const Change& ch : c.changes) {
        if (ch.item >= root_->items.size() || ch.value.size() != 4)
            continue;
        const auto out = std::find(block.outputs.begin(), block.outputs.end(), vm_.module.as_io(root_->items[ch.item].entry));
        if (out == block.outputs.end() || !(u32_at(ch.value, 0) & pg::object_flags::IoActive) || open(*out))
            continue;
        ++s_.opened;
        wrong = wrong || !(may_open >> (out - block.outputs.begin()) & 1);
    }
    if (wrong)
        problem(where(*rec_) + ": call " + std::to_string(cursor_) + " of " + row.name +
                " ends in a way its row of the block table rules out");
}

// The signature check (n3-compile.md C3) of the call `c` the record names
// next, of `block`, before it runs (real or not). The frame lines held for
// it count as in a local call or in another; a flag line in a local call is
// a problem (another behaviour's state bits). A local call's c lines must be
// inside the block's reach (lean::may_change: its own flags by the bits the
// line changes from the store's value, which is CK's before the call).
// A call with a row first counts the operations it reaches (the census of
// C6); one those operations make opaque is not a local call.
void Replayer::check_signature(const Call& c, pg::BehaviorId block) {
    const pg::Behavior& b = *vm_.module.behavior(block);
    // A build without the CK layer names no function a callback put in.
    const lean::BlockRow* row = lean::signature_of(vm_.module, block, vm_.kernels.host_name(b.function.host));
    if (row)
        check_opened(c, b, *row);
    if (row && !row->is(lean::block::Local))
        row = nullptr;
    if (row) {
        for (const std::optional<pg::Guid>& g : lean::operations_reached(vm_.module, vm_.interp.values(), block, *row)) {
            if (g)
                ++s_.operations[{g->d1, g->d2}];
            else
                ++s_.operations_untold;
        }
        if (!lean::local_block(vm_.module, vm_.interp.values(), block, *row)) {
            ++s_.opaque_by_operations;
            row = nullptr;
        }
    }
    const auto call = [this] { return where(*rec_) + ": call " + std::to_string(cursor_); };
    if (const auto it = within_.find({rec_->seq, static_cast<std::int32_t>(cursor_)}); it != within_.end()) {
        for (std::size_t k = 0; k < Summary::FrameKindCount; ++k)
            s_.within[row ? Summary::InLocal : Summary::InOther][k] += it->second[k];
        if (row && it->second[Summary::FrameFlag] > 0)
            problem(call() + " of " + row->name + ", a local call, has flag lines");
        within_.erase(it);
    }
    if (!row)
        return;
    Summary::Signed& n = s_.signed_calls[static_cast<std::size_t>(row - lean::block_table().data())];
    ++n.calls;
    const lean::Reach reach = lean::reach(vm_.module, vm_.interp.values(), block);
    for (const Change& ch : c.changes) {
        ++n.changes;
        if (ch.item >= root_->items.size())
            continue;  // load() reports it
        const state::ItemRef& item = root_->items[ch.item];
        std::uint32_t changed = 0;
        if (item.kind == state::ItemKind::BehaviorFlags) {
            // A value of the wrong size counts as outside: every bit changed.
            const Bytes before = state::item_value(vm_.module, vm_.store, item);
            changed = ch.value.size() != 4 ? ~0u : (before.size() == 4 ? u32_at(before, 0) : 0) ^ u32_at(ch.value, 0);
        }
        if (!lean::may_change(reach, item, changed)) {
            ++n.outside;
            problem(call() + " of " + row->name + ", a local call, changes item " + std::to_string(ch.item) +
                    ", outside its reach");
        }
    }
}

// A line of the safe-point log (Options::log) for the record being replayed,
// taken before the block call (the state the block sees) or at the record's
// end: two FNV-1a hashes over the root's mirror (the walk its structure block
// gave), item by item, each value as the file writes it (an opaque one as its
// length: its bytes may hold heap addresses) with its length: one over the
// parameter values and the items of `block` (none at the end), one over every
// item.
void Replayer::log_point(const char* what, pg::BehaviorId block) {
    std::uint64_t own = 0xcbf29ce484222325ull;
    std::uint64_t all = own;
    const auto add = [](std::uint64_t& h, const Bytes& value) {
        const auto byte = [&h](std::uint8_t b) {
            h ^= b;
            h *= 0x100000001b3ull;
        };
        const std::size_t n = value.size();
        for (int k = 0; k < 4; ++k)
            byte(static_cast<std::uint8_t>(n >> (8 * k)));
        for (const std::uint8_t b : value)
            byte(b);
    };
    for (std::size_t i = 0; i < root_->items.size(); ++i) {
        const state::ItemRef& item = root_->items[i];
        const Bytes value =
            state::result_of(item.kind, as_file_value(*root_, i, state::item_value(vm_.module, vm_.store, item)));
        add(all, value);
        if (is_value_kind(static_cast<int>(item.kind)) || item.behavior == block)
            add(own, value);
    }
    char buf[128];
    std::snprintf(buf, sizeof buf, "%lld\t%s\t%u\t%016llx\t%016llx\n", static_cast<long long>(rec_->seq), what,
                  block.index, static_cast<unsigned long long>(own), static_cast<unsigned long long>(all));
    *options_.log << buf;
}

// After the replay edited the module (a structure block, a release): every
// object is told, then checked against its entry. A difference is a problem of the edit.
void Replayer::sync_handles() {
    real_.sync();
    const FieldCheck f = real_.check_fields();
    s_.field_checks += f.checked;
    s_.field_differing += f.differing;
    if (f.differing)
        problem("after an edit an object differs from its entry, " + f.first);
}

// A type line against the VM's registry, in a build that registers types
// (CK's own, n1-handles.md H5): the same name, DefaultSize, dwFlags and
// DerivedFrom, or a difference (a problem); a GUID the registry does not
// have is a type a plug-in registers, listed by name. A line with an index
// (H9) also has CK's type index, which must be the registry's.
void Replayer::check_type(pg::Guid g, Fields& f) {
    if (vm_.types.count() == 0)
        return;
    ++s_.type_lines;
    pg::Name nm;
    name(f.get("name"), nm);
    const value::TypeDesc* t = vm_.types.type(g);
    if (!t) {
        s_.types_not_builtin.push_back(nm ? *nm : std::string("NULL"));
        return;
    }
    char id[24];
    std::snprintf(id, sizeof id, "%08x:%08x", g.d1, g.d2);
    if (const std::optional<std::string_view> index_text = f.find("index")) {
        std::int32_t index = -1;
        if (dec(*index_text, index) && index == vm_.types.index_of(g)) {
            ++s_.type_index_same;
        } else {
            ++s_.type_index_differ;
            problem(std::string("type ") + id + " (\"" + t->name + "\") has CK's index " + std::string(*index_text) +
                    ", the registry's " + std::to_string(vm_.types.index_of(g)));
        }
    }
    std::uint32_t size = 0;
    std::uint32_t flags = 0;
    pg::Guid derived;
    if (dec(f.get("size"), size) && hex(f.get("flags"), flags) && guid(f.get("derived"), derived) && nm &&
        *nm == t->name && size == t->default_size && flags == t->flags && derived == t->derived_from) {
        ++s_.types_same;
        return;
    }
    ++s_.types_differ;
    problem(std::string("type ") + id + " (\"" + t->name + "\") differs from CK's own: name, size, flags or DerivedFrom");
}

// The start of a CK frame: CKBehaviorManager::PreProcess clears
// EXECUTEDLASTFRAME on the behaviours executed since its last call
// (Interpreter::begin_frame). Called once when a record's tick (CK's main
// tick count, one per CKContext::Process) is past the last one; ticks with
// no record in between leave the list empty, so one call stands for all.
void Replayer::frame_start(const Record& r) {
    if (r.tick < tick_) {
        problem(where(r) + ": tick " + std::to_string(r.tick) + " after tick " + std::to_string(tick_));
        return;
    }
    if (r.tick == tick_)
        return;
    tick_ = r.tick;
    if (s_.frames.frames > 0)
        return;  // a file with frame records starts its frames at its frame lines (frames.cpp)
    vm_.interp.begin_frame();
    ++s_.frame_starts;
}

void Replayer::hold(const std::vector<std::uint32_t>& walk, const std::vector<std::uint32_t>& refs, int delta) {
    const auto change = [this, delta](std::uint32_t id, bool in_walk) {
        Holding& h = holding_[id];
        std::uint32_t& n = in_walk ? h.walk : h.refs;
        n = static_cast<std::uint32_t>(static_cast<std::int64_t>(n) + delta);
        if (h.walk == 0 && h.refs == 0) {
            // No live root holds the object any more: it is gone in CK, and its
            // CK_ID may name a new object later.
            if (const auto it = vm_.objects.find(id); it != vm_.objects.end()) {
                vm_.module.free_entry(it->second.entry);
                vm_.objects.erase(it);
                ++s_.entries_freed;
            }
            holding_.erase(id);
        }
    };
    for (std::uint32_t id : walk)
        change(id, true);
    for (std::uint32_t id : refs)
        change(id, false);
}

// A root that is gone (final gone), whose CK_ID went to another object or
// whose trace ended (final last), or that is no longer traced (drop) lets go
// of its objects; the store drops the state of those freed.
void Replayer::release(RootState& rs) {
    hold(rs.walk_ids, rs.ref_ids, -1);
    vm_.store.sync(vm_.module);
    sync_handles();
    rs.walk_ids.clear();
    rs.ref_ids.clear();
    rs.installed = false;
    rs.synced = false;
    ++s_.releases;
}

// Installs one structure block of root `num` into the VM and checks it (pass
// 0). The entries keep their state across it, as CK objects keep their
// fields: new entries get their initial state, freed ones lose it
// (Store::sync), and the root's walk is registered with the store. Every
// other installed root's mirror must come through unchanged, a rewrite
// included.
bool Replayer::install(const Record& r, int num, RootState& rs) {
    const std::string head = "pass 0, root " + std::to_string(r.root) + " exec " + std::to_string(r.number) + ": ";
    rs.installed = false;

    std::map<int, std::vector<state::Item>> kept;
    for (const auto& [n, other] : roots_) {
        if (n == num || !other.installed)
            continue;
        std::optional<std::vector<state::Item>> mir = state::mirror(vm_.module, vm_.store, other.root);
        if (!mir) {
            problem(head + "root " + std::to_string(n) + " has no mirror before the install");
            return false;
        }
        kept[n] = std::move(*mir);
    }

    Installed got;
    std::string error;
    StructureWriter writer(vm_, stale_, s_, kernel_, hosts_, holding_, {rs.walk_ids, rs.ref_ids});
    if (!writer.write(r.struct_lines, got, error)) {
        vm_.module.touch(rs.root);
        vm_.store.sync(vm_.module);  // a half-written module still gets its state
        sync_handles();
        problem(head + error);
        return false;
    }
    keep_loaded(got);
    for (const pg::Ref e : got.entries)
        vm_.module.tell_changed(e);  // written past the edits, which would say it
    vm_.module.touch(got.root);
    // The new block holds its objects before the old one lets go, so the
    // objects in both keep their entries.
    hold(got.walk_ids, got.ref_ids, +1);
    hold(rs.walk_ids, rs.ref_ids, -1);
    rs.walk_ids = got.walk_ids;
    rs.ref_ids = got.ref_ids;
    vm_.store.sync(vm_.module);
    sync_handles();
    const std::optional<std::uint64_t> refs = read_back(vm_.module, vm_.objects, r.struct_lines, got.entries, error);
    if (!refs) {
        problem(head + error);
        return false;
    }
    rs.root = got.root;
    rs.items = state::walk(vm_.module, rs.root);

    // The walk must meet the entries in the order the block lists them
    // (CKDiagOracle's Collect numbers them as its walk meets them). An
    // operation is not a walk position (its three parameters are), so the O
    // lines are left out of the expected order.
    std::map<std::uint32_t, std::uint32_t> line_of;  // entry number -> structure entry #n
    std::vector<std::uint32_t> expect;
    for (std::size_t n = 0; n < got.entries.size(); ++n) {
        line_of[got.entries[n].index] = static_cast<std::uint32_t>(n);
        if (vm_.module.kind(got.entries[n]) != pg::Kind::Operation)
            expect.push_back(static_cast<std::uint32_t>(n));
    }
    std::vector<std::uint32_t> met;
    std::vector<bool> seen(got.entries.size(), false);
    rs.flags_item.assign(vm_.module.entry_count(), -1);
    rs.in_walk.assign(vm_.module.entry_count(), false);
    rs.items_of.assign(vm_.module.entry_count(), {});
    rs.opaque.assign(rs.items.size(), false);
    for (std::size_t i = 0; i < rs.items.size(); ++i) {
        const state::ItemRef& it = rs.items[i];
        if (vm_.module.kind(it.entry)) {
            rs.in_walk[it.entry.index] = true;
            rs.items_of[it.entry.index].push_back(static_cast<std::uint32_t>(i));
        }
        const auto n = line_of.find(it.entry.index);
        if (!vm_.module.kind(it.entry) || n == line_of.end())
            continue;  // empty, stale, or an object outside the block
        if (it.kind == state::ItemKind::BehaviorFlags && rs.flags_item[it.entry.index] < 0)
            rs.flags_item[it.entry.index] = static_cast<std::int32_t>(i);
        if (is_value_kind(static_cast<int>(it.kind))) {
            if (const pg::Param* p = vm_.module.param(vm_.module.as_param(it.entry))) {
                const auto t = types_.find({p->type.d1, p->type.d2});
                rs.opaque[i] = t != types_.end() && t->second.opaque;
            }
        }
        if (!seen[n->second]) {
            seen[n->second] = true;
            met.push_back(n->second);
        }
    }
    if (met != expect) {
        std::size_t k = 0;
        while (k < met.size() && k < expect.size() && met[k] == expect[k])
            ++k;
        problem(head + "the walk meets the entries in another order: at position " + std::to_string(k) +
                " it meets " + (k < met.size() ? "#" + std::to_string(met[k]) : std::string("nothing")) +
                ", the block lists " + (k < expect.size() ? "#" + std::to_string(expect[k]) : std::string("nothing")));
        return false;
    }
    if (rs.items.size() != r.mirror.size()) {
        problem(head + "the walk has " + std::to_string(rs.items.size()) + " items, the mirror " +
                std::to_string(r.mirror.size()));
        return false;
    }
    for (std::size_t i = 0; i < r.mirror.size(); ++i) {
        if (static_cast<int>(rs.items[i].kind) != r.mirror[i].kind) {
            problem(head + "item " + std::to_string(i) + " has kind " +
                    std::to_string(static_cast<int>(rs.items[i].kind)) + ", the mirror kind " +
                    std::to_string(r.mirror[i].kind));
            return false;
        }
    }

    // Another root's walk must not have changed under it.
    if (got.touched_others) {
        for (const auto& [n, other] : roots_) {
            if (n != num && other.installed && state::walk(vm_.module, other.root) != other.items)
                problem(head + "the block changed the walk of root " + std::to_string(n));
        }
    }

    // Own state of blocks loaded before (n1-handles.md H7): after a rewrite of
    // the root it is not trusted (Calculator rebuilds its tree only when the
    // expression changes, so restored state would never rebuild it), unless
    // its row rebuilds it with a second load message (H9, below).
    mark_own(rs);
    if (r.rewrite)
        for (const pg::BehaviorId b : rs.own_of)
            if (const pg::Behavior* beh = vm_.module.behavior(b);
                beh && !real_.kernels()[*row_of(*beh)].state_from_load)
                lose_own_state(b);

    if (!vm_.store.has_script(rs.root) && !vm_.store.add_script(vm_.module, rs.root)) {
        problem(head + "the store refuses the root");
        return false;
    }
    for (std::size_t i = 0; i < r.mirror.size(); ++i) {
        if (!load(rs, i, r.mirror[i].value)) {
            problem(head + "item " + std::to_string(i) + " cannot take its value " + hex_text(r.mirror[i].value));
            return false;
        }
    }
    const std::optional<std::vector<state::Item>> mir = state::mirror(vm_.module, vm_.store, rs.root);
    if (!mir) {
        problem(head + "no mirror");
        return false;
    }
    for (std::size_t i = 0; i < r.mirror.size(); ++i) {
        const Bytes v = as_file_value(rs, i, (*mir)[i].value);
        if (v != r.mirror[i].value) {
            problem(head + "item " + std::to_string(i) + " reads back as " + hex_text(v) + ", the file has " +
                    hex_text(r.mirror[i].value));
            return false;
        }
    }
    // The whole module, not only this block: a referrer installed earlier
    // is not read back again when this block changes the table.
    if (const std::string v = object_table_violation(vm_.module, vm_.objects, s_.table_entries_checked); !v.empty()) {
        problem(head + v);
        return false;
    }
    if (r.rewrite)
        rebuild_own_state(rs);
    bind_operations(got);
    if (!load_blocks(r, rs, got, head))
        return false;
    // The load callbacks included: a value written then (Streaming Event's
    // load writes its output, which propagates) must not reach another root.
    for (const auto& [n, items] : kept) {
        const std::optional<std::vector<state::Item>> now = state::mirror(vm_.module, vm_.store, roots_.at(n).root);
        if (!now || *now != items) {
            problem(head + "the install changed the state of root " + std::to_string(n));
            return false;
        }
        ++s_.mirrors_kept;
    }
    ++s_.struct_ok;
    s_.refs_read_back += *refs;
    rs.installed = true;
    if (s_.times)
        time_compiling(rs);
    // The trace gives a script's structure with its first record, after the
    // pass that runs it began: what a host's load would leave to the pass.
    const std::uint64_t made = vm_.lean.counts().batch;
    vm_.interp.prepare();
    s_.made_at_blocks += vm_.lean.counts().batch - made;
    return true;
}

// Times::empty_cache_ns, filled_cache_ns and link_ns, for this root as it is now.
void Replayer::time_compiling(const RootState& rs) {
    own::Node* const graph = vm_.store.nodes().find(rs.root);
    if (!graph || !own::OwnGraph(vm_.module, vm_.store.nodes()).is_graph(*graph))
        return;
    Times& t = *s_.times;
    Clock::time_point last = Clock::now();
    const auto lap = [&last](std::int64_t& to) {
        const Clock::time_point now = Clock::now();
        to += std::chrono::duration_cast<std::chrono::nanoseconds>(now - last).count();
        last = now;
    };
    const std::uint64_t compiled = timed_cache_.compiles();
    timed_cache_.get(own::read(vm_.module, vm_.store.nodes(), *graph, {}, {}).source)->code();
    lap(t.empty_cache_ns);
    own::OwnReading again = own::read(vm_.module, vm_.store.nodes(), *graph, {}, {});
    const std::shared_ptr<const lean::Compiled> code = timed_cache_.get(std::move(again.source));
    code->code();
    lap(t.filled_cache_ns);
    own::OwnHost host(vm_.module, vm_.store.nodes(), vm_.lean);
    lean::Instance<own::OwnHost> instance = lean::link(host, code, std::move(again.records));
    lean::link_code(instance);
    lap(t.link_ns);
    ++t.instances;
    t.instructions += code->code().code.size();
    t.compiled += timed_cache_.compiles() - compiled;
}

namespace {

std::pair<std::uint32_t, std::uint32_t> key_of(pg::Ref e) {
    return {e.index, e.generation};
}

// A program::Kernel as the structure lines name it (oracle-trace.md 4.3):
// "proto" for a prototype import's function or callback (the CK layer
// names the prototype's own one so, Context::kernel_for), "host" for any
// other, "none" for none.
std::string_view kernel_text(pg::Kernel k) {
    return k.host != 0 ? "host" : k.prototype ? "proto" : "none";
}

}  // namespace

Loaded* Replayer::loaded(pg::Ref entry) {
    const auto it = loaded_.find(key_of(entry));
    return it == loaded_.end() ? nullptr : &it->second;
}

// The real kernel row of a block's prototype GUID; CK binds a block by GUID
// alone (CKGetPrototypeFromGuid), whatever its version.
std::optional<std::size_t> Replayer::row_of(const pg::Behavior& block) const {
    const pg::Prototype* proto = vm_.module.prototype(block.prototype);
    const std::vector<RealKernel>& kernels = real_.kernels();
    for (std::size_t k = 0; proto && k < kernels.size(); ++k)
        if (kernels[k].guid == proto->guid)
            return k;
    return std::nullopt;
}

// CK loads a block once (CKFile.cpp FinishLoading); a structure block that
// lists it again, a rewrite of its root, writes its function, callback and
// binding from the line, so what its load left goes back.
void Replayer::keep_loaded(const Installed& got) {
    for (const pg::Ref e : got.entries) {
        const Loaded* l = loaded(e);
        pg::Behavior* b = l ? vm_.module.behavior_mut(vm_.module.as_behavior(e)) : nullptr;
        if (!b)
            continue;
        b->function = l->function;
        b->callback = l->callback;
        b->binding = l->binding;
    }
}

// Which items are the own state of a loaded block whose row keeps one
// (RealBlock::own_state: Calculator's parse tree in its Buffer local): every
// value item of its locals. load() never writes the opaque ones and drops
// the block to the replay kernel when the record changes any of them.
void Replayer::mark_own(RootState& rs) {
    const pg::Module& m = vm_.module;
    rs.own_of.assign(rs.items.size(), {});
    for (std::size_t i = 0; i < rs.items.size(); ++i) {
        const pg::Param* p = m.param(m.as_param(rs.items[i].entry));
        const pg::BehaviorId owner = p && p->cls == pg::ParamClass::Local ? m.as_behavior(p->owner) : pg::BehaviorId{};
        const pg::Behavior* b = m.behavior(owner);
        const std::optional<std::size_t> row = b && loaded(owner) ? row_of(*b) : std::nullopt;
        if (row && real_.kernels()[*row].own_state && is_value_kind(static_cast<int>(rs.items[i].kind)))
            rs.own_of[i] = owner;
    }
}

// After a rewrite of its root, the own state of a loaded block whose row
// rebuilds it from its locals and parameter types (state_from_load: Op)
// is rebuilt the way the load built it: CKM_BEHAVIORLOAD again, with the
// mirror loaded. CK loads a block once and kept that state all along; what
// the replay rebuilds is the same function of the same locals and types
// (DoOp.cpp DoOperaCallBack, the instance with three locals). The block keeps
// its state from here on, whatever it was before.
void Replayer::rebuild_own_state(RootState& rs) {
    std::vector<pg::BehaviorId> blocks;
    for (const pg::BehaviorId b : rs.own_of) {
        const pg::Behavior* beh = vm_.module.behavior(b);
        if (beh && real_.kernels()[*row_of(*beh)].state_from_load &&
            std::find(blocks.begin(), blocks.end(), b) == blocks.end())
            blocks.push_back(b);
    }
    for (const pg::BehaviorId b : blocks) {
        real_.reload(b);
        loaded(b)->lost = false;
        ++s_.own_state_rebuilt;
    }
    if (!blocks.empty()) {
        vm_.store.sync(vm_.module);
        sync_handles();
    }
}

void Replayer::lose_own_state(pg::BehaviorId block) {
    Loaded* l = loaded(block);
    if (l && !l->lost) {
        l->lost = true;
        ++s_.own_state_lost;
    }
}

// The load path (n1-handles.md H7, the order in the replay). CK loads a
// level's objects with their state, binds every block (CKBehavior::Load:
// InitFctPtrFromGuid), then sends every block CKM_BEHAVIORLOAD (CKFile.cpp
// FinishLoading), whose callback may read the state (Interpolator reads a
// setting), give the block another function (Counter, Interpolator) or write
// its locals (Calculator). So, with the mirror loaded (install), the blocks
// of a compiled prototype new to the VM are bound and sent the message in the
// block's order, the structure must still read back as the block names it,
// with the same walk, and the mirror is loaded again but for the own state
// of those blocks (mark_own). Every block of a compiled prototype the block
// lists, new or loaded before, must then have the function (none / proto /
// host), callback and mask its line names; a function that does not goes
// back to the line's, so that the replay goes on as before. The order of the
// load callbacks among themselves is not checked: none of the compiled ones
// reads what another one writes (read in each source's CKM_BEHAVIORLOAD
// case: Counter, Sequencer, Streaming Event, Calculator, Interpolator).
bool Replayer::load_blocks(const Record& r, RootState& rs, const Installed& got, const std::string& head) {
    pg::Module& m = vm_.module;
    std::vector<std::size_t> listed;  // structure entry numbers of compiled prototypes' blocks
    std::vector<std::size_t> fresh;   // ... the VM has not loaded yet
    for (std::size_t n = 0; n < got.entries.size(); ++n) {
        const pg::Behavior* b = m.behavior(m.as_behavior(got.entries[n]));
        if (!b || b->kind != pg::BehaviorKind::Function || !row_of(*b))
            continue;
        listed.push_back(n);
        if (!loaded(got.entries[n]))
            fresh.push_back(n);
    }

    if (!fresh.empty()) {
        std::vector<std::pair<pg::Ref, pg::Guid>> types;  // the parameters of the structure and their types
        const auto type_of = [&m](pg::Ref e) -> std::optional<pg::Guid> {
            if (const pg::ParamIn* p = m.param_in(m.as_param_in(e)))
                return p->type;
            if (const pg::Param* p = m.param(m.as_param(e)))
                return p->type;
            return std::nullopt;
        };
        std::vector<std::pair<pg::BehaviorId, pg::Behavior>> blocks;  // the behaviours of the structure
        for (const pg::Ref e : got.entries) {
            if (const auto t = type_of(e))
                types.emplace_back(e, *t);
            if (const pg::Behavior* b = m.behavior(m.as_behavior(e)))
                blocks.emplace_back(m.as_behavior(e), *b);
        }
        for (const std::size_t n : fresh) {
            const pg::BehaviorId id = m.as_behavior(got.entries[n]);
            ++s_.loads;
            if (!real_.load(id, m.prototype(m.behavior(id)->prototype)->guid)) {
                ++s_.loads_failed;
                problem(head + "the binding of behaviour CK_ID " + std::to_string(m.behavior(id)->object_id) +
                        " failed");
            }
            const pg::Behavior& b = *m.behavior(id);
            loaded_[key_of(id)] = {b.function, b.callback, b.binding};
        }
        vm_.store.sync(m);
        sync_handles();
        for (const auto& [e, t] : types)
            if (type_of(e) != t)
                ++s_.callback_retypes;
        // The binding rewrites the behaviour flags (InitFctPtrFromPrototype:
        // the prototype's are or-ed in, LOCKED climbs or goes); CK's load did
        // the same before the trace was written, so nothing but the function,
        // the callback and the binding may change.
        for (auto [id, before] : blocks) {
            const pg::Behavior& after = *m.behavior(id);
            before.function = after.function;
            before.callback = after.callback;
            before.binding = after.binding;
            before.structure_version = after.structure_version;
            if (!(before == after))
                problem(head + "the load changed a field of behaviour CK_ID " + std::to_string(after.object_id) +
                        " other than its function, callback and binding");
        }
        std::string error;
        if (!read_back(m, vm_.objects, r.struct_lines, got.entries, error)) {
            problem(head + "after the load callbacks: " + error);
            return false;
        }
        if (state::walk(m, rs.root) != rs.items) {
            problem(head + "the load callbacks changed the walk");
            return false;
        }
    }

    std::vector<std::string_view> lines;  // the entry lines, #n at n (X lines come last)
    for (const std::string& line : r.struct_lines)
        if (line.compare(0, 2, "X\t") != 0)
            lines.push_back(line);
    for (const std::size_t n : listed) {
        const pg::BehaviorId id = m.as_behavior(got.entries[n]);
        pg::Behavior& b = *m.behavior_mut(id);
        Loaded& l = *loaded(id);
        Fields f = fields(split(lines[n], '\t'), 2);
        const std::string_view fn = f.get("fn");
        const std::string block = "entry #" + std::to_string(n) + " (\"" + (b.name ? *b.name : "NULL") + "\")";
        if (kernel_text(b.function) == fn) {
            ++s_.fn_same;
        } else {
            ++s_.fn_differ;
            problem(head + block + ": after its load its function is " + std::string(kernel_text(b.function)) +
                    ", the line has fn=" + std::string(fn));
            b.function = fn == "host" ? pg::Kernel{{}, hosts_.replay} : fn == "proto" ? pg::Kernel{b.prototype, 0}
                                                                                     : pg::Kernel{};
            l.function = b.function;
        }
        std::uint32_t mask = 0;
        const std::optional<std::uint32_t> bound = real_.callback_mask(b.binding);
        if (kernel_text(b.callback) == f.get("cb") && hex(f.get("cbmask"), mask) && bound == mask) {
            ++s_.callback_same;
        } else {
            ++s_.callback_differ;
            problem(head + block + ": after its load its callback or mask is not cb=" + std::string(f.get("cb")) +
                    " cbmask=" + std::string(f.get("cbmask")));
        }
        // The interpreter calls the replay kernel whatever function the block
        // has; call_real runs the real one.
        if (b.function.host != 0)
            vm_.kernels.add_host(b.function.host, kernel_);
        else if (const pg::Prototype* p = m.prototype(b.function.prototype))
            vm_.kernels.add(p->guid, p->version, kernel_);
    }
    if (fresh.empty())
        return true;

    mark_own(rs);
    for (const std::size_t n : fresh)
        if (real_.kernels()[*row_of(*m.behavior(m.as_behavior(got.entries[n])))].own_state)
            ++s_.own_state;
    for (std::size_t i = 0; i < r.mirror.size(); ++i) {
        if (!load(rs, i, r.mirror[i].value)) {
            problem(head + "after the load callbacks, item " + std::to_string(i) + " cannot take its value " +
                    hex_text(r.mirror[i].value));
            return false;
        }
    }
    const std::optional<std::vector<state::Item>> mir = state::mirror(m, vm_.store, rs.root);
    for (std::size_t i = 0; mir && i < r.mirror.size(); ++i) {
        const Bytes v = as_file_value(rs, i, (*mir)[i].value);
        if (v != r.mirror[i].value) {
            problem(head + "after the load callbacks, item " + std::to_string(i) + " reads back as " + hex_text(v) +
                    ", the file has " + hex_text(r.mirror[i].value));
            return false;
        }
    }
    return mir.has_value();
}

// The start of a replayed record whose root the store followed: compares the
// store with the start CK had, writes the x lines, and puts back what else
// the store holds otherwise. Every mismatch is a start difference of the
// record, so it reaches RESULT like any other difference.
//
// x lines: "in the store" when the store already holds that value, i.e. the
// replay predicted it (in the two traces only the frame start does); "not
// predicted" otherwise: written between two records of the root by anything
// the replay does not model, another traced root's block included (the
// replay kernel writes only the executing root's own c lines and does not
// propagate). Telling another root's propagation from a real outside write
// needs real propagation (H5) or more records from the exporter (H9).
//
// EXECUTEDLASTFRAME, per behaviour item, from the bit at the end of the
// root's last record (`before`), in the store before the x lines (`store`)
// and at this start in CK (`now`): cleared by CK and clear in the store is a
// predicted clear; wherever the store and CK differ it is a mismatch. The x
// lines would repair a missed clear and a bit set outside, so the bit is
// compared before they are written. Compiled code does not keep it: a run on
// that does not look.
void Replayer::check_start(const Record& r, RootState& rs, const std::map<std::uint32_t, Bytes>& before_x) {
    constexpr std::uint32_t Elf = pg::behavior_flags::ExecutedLastFrame;
    std::optional<std::vector<state::Item>> mir = state::mirror(vm_.module, vm_.store, rs.root);
    if (!mir) {
        problem(where(r) + ": no mirror at the start");
        return;
    }
    std::vector<Bytes> have(mir->size());
    for (std::size_t i = 0; i < mir->size(); ++i)
        have[i] = as_file_value(rs, i, (*mir)[i].value);

    std::uint64_t diffs = 0;
    std::vector<bool> listed(have.size(), false);  // items already counted as a difference
    const auto differ = [&](std::size_t i, const std::string& what) {
        if (diffs == 0)
            difference(where(r) + ": at the start, item " + std::to_string(i) + " (kind " +
                       std::to_string(rs.kinds[i]) + ") " + what);
        ++diffs;
        listed[i] = true;
    };
    for (std::size_t i = 0; i < rs.kinds.size() && i < have.size(); ++i) {
        if (rs.kinds[i] != 0 || !options_.reference)
            continue;
        const auto x = before_x.find(static_cast<std::uint32_t>(i));
        const Bytes& old = x != before_x.end() ? x->second : rs.expected[i];
        const bool before = (u32_at(old, 0) & Elf) != 0;
        const bool now = (u32_at(rs.expected[i], 0) & Elf) != 0;
        const bool store = (u32_at(have[i], 0) & Elf) != 0;
        if (store == now) {
            s_.ff_predicted += before && !now ? 1 : 0;
        } else if (before && !now) {
            ++s_.ff_missed;
            differ(i, "still has EXECUTEDLASTFRAME in the store, CK cleared it (missed)");
        } else if (before) {
            ++s_.ff_carried;
            differ(i, "has EXECUTEDLASTFRAME clear in the store, CK kept it (carried)");
        } else if (now) {
            ++s_.ff_set_outside;
            differ(i, "has EXECUTEDLASTFRAME clear in the store, CK set it between two records");
        } else {
            ++s_.ff_store_only;
            differ(i, "has EXECUTEDLASTFRAME set in the store only");
        }
    }

    bool loaded = true;
    for (const Change& ch : r.x) {
        const bool in_store = ch.item < have.size() && have[ch.item] == ch.value;
        ++(in_store ? s_.x_in_store : s_.x_not_predicted);
        if (!in_store && ch.item < rs.kinds.size())
            ++s_.x_not_predicted_by_kind[static_cast<std::size_t>(rs.kinds[ch.item])];
        loaded = load(rs, ch.item, ch.value) && loaded;
        if (ch.item < have.size())
            have[ch.item] = ch.value;
    }
    if (!loaded)
        problem(where(r) + ": an x line cannot be loaded");

    // What the store still holds otherwise: written back from the record.
    for (std::size_t i = 0; i < have.size() && i < rs.expected.size(); ++i) {
        if (compared_value(rs, i, have[i]) == compared_value(rs, i, rs.expected[i]))
            continue;
        if (!listed[i])
            differ(i, "is " + hex_text(have[i]) + " in the store, the record " + hex_text(rs.expected[i]));
        load(rs, i, rs.expected[i]);
    }
    if (diffs > 0) {
        ++s_.diff_start;
        s_.diff_start_items += diffs;
    }
}

void Replayer::replay(Record& r, RootState& rs, const std::map<std::uint32_t, Bytes>& before_x) {
    ++s_.comparable;
    const bool compared = s_.comparable % options_.compare_every == 0;
    const std::uint64_t start_diffs = s_.diff_start;
    // The start state. A structure block was loaded by pass 0; a root the
    // store followed gets its x lines; after a difference or a record not
    // replayed, the whole state is loaded again.
    if (r.has_struct) {
        ++s_.ff_struct_records;
    } else if (rs.synced && !compared) {
        for (const Change& ch : r.x)
            load(rs, ch.item, ch.value);
    } else if (rs.synced) {
        check_start(r, rs, before_x);
    } else {
        ++s_.ff_unchecked_records;
        s_.x_unclassified += r.x.size();
        bool loaded = true;
        for (std::size_t i = 0; i < rs.expected.size(); ++i)
            loaded = load(rs, i, rs.expected[i]) && loaded;
        if (!loaded)
            problem(where(r) + ": the start state cannot be loaded");
    }

    // One interpreter for the whole trace: its executed-behaviours list
    // (CKBehaviorManager::m_Behaviors) runs across records and is cleared by
    // frame_start.
    vm_.interp.set_max_iterations(limit_for(r.seq));
    // The frame time is the record's (CKBehaviorManager::Execute writes it
    // into the shared behaviour context before its pass); a record of an
    // older file has none, and the blocks that read it stay on the replay
    // kernel (Gate::NoFrameTime).
    vm_.interp.set_delta_time(std::bit_cast<float>(r.dt.value_or(0)));
    rec_ = &r;
    root_ = &rs;
    cursor_ = 0;
    diverged_ = false;
    divergence_.clear();
    real_differs_ = false;
    // Only the execution is timed: not loading the start before it, nor the
    // log line and the comparison after it. The root's lean code is there
    // since its structure block or the pass's beginning.
    if (s_.times) {
        timed_ = &s_.times->roots[r.root];
        timed_->name = rs.name;
        ++timed_->executions;
    }
    const std::uint64_t executes = vm_.lean.executes();
    const lean::Generic generic = vm_.lean.generic();
    const Clock::time_point start = timed_ ? Clock::now() : Clock::time_point();
    const std::int32_t ret = vm_.interp.execute(rs.root);
    if (timed_) {
        timed_->total_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
        timed_ = nullptr;
    }
    if (!options_.reference)
        count_bodies(r, rs, executes, generic);
    if (options_.log)
        log_point("end", {});
    rec_ = nullptr;
    root_ = nullptr;

    bool differs = s_.diff_start != start_diffs || real_differs_;
    if (diverged_) {
        differs = true;
        difference(where(r) + ": " + divergence_);
    } else if (cursor_ < r.calls.size()) {
        differs = true;
        ++s_.diff_missing_calls;
        difference(where(r) + ": " + std::to_string(cursor_) + " block calls, the record has " +
                   std::to_string(r.calls.size()));
    }
    if (ret != r.end_value) {
        differs = true;
        ++s_.diff_end_value;
        difference(where(r) + ": Execute returns " + std::to_string(ret) + ", the record " +
                   std::to_string(r.end_value));
    }

    // The expected end: start + x (already in) + every c + p.
    bool ok = true;
    for (const Call& c : r.calls)
        ok = apply(rs.expected, c.changes) && ok;
    ok = apply(rs.expected, r.p) && ok;
    if (!ok) {
        rs.known = false;
        rs.synced = false;
        return;
    }
    if (!compared) {
        ++s_.not_compared;
        rs.synced = !differs;
        s_.diff_records += differs ? 1 : 0;
        return;
    }
    const std::optional<std::vector<state::Item>> got = state::mirror(vm_.module, vm_.store, rs.root);
    std::uint64_t items = 0;
    bool in_flight = false;
    bool stack_left = false;
    for (std::size_t i = 0; got && i < rs.expected.size(); ++i) {
        const Bytes& want = rs.expected[i];
        if (rs.kinds[i] == 7 && want.size() >= 8) {
            const std::uint32_t delayed = u32_at(want, 0);
            in_flight = in_flight || delayed > 0;
            stack_left = stack_left || u32_at(want, 4 + 4 * static_cast<std::size_t>(delayed)) > 0;
        }
        const Bytes have = as_file_value(rs, i, (*got)[i].value);
        if (compared_value(rs, i, have) == compared_value(rs, i, want))
            continue;
        if (items == 0)
            difference(where(r) + ": item " + std::to_string(i) + " (kind " + std::to_string(rs.kinds[i]) +
                       ") expected " + hex_text(want) + ", got " + hex_text(have));
        ++items;
    }
    s_.records_delayed_list += in_flight ? 1 : 0;
    s_.records_stack_left += stack_left ? 1 : 0;
    if (!got) {
        items = 1;
        difference(where(r) + ": no mirror");
    }
    if (items > 0) {
        differs = true;
        ++s_.diff_mirror;
        s_.diff_items += items;
    }
    if (differs) {
        ++s_.diff_records;
        rs.synced = false;
    } else {
        ++s_.same;
        rs.synced = true;
    }
}

void Replayer::count_bodies(const Record& r, const RootState& rs, std::uint64_t executes, const lean::Generic& before) {
    Summary::Bodies& b = s_.bodies[r.root];
    b.name = rs.name;
    ++b.executions;
    b.executes += vm_.lean.executes() - executes;
    b.generic += vm_.lean.generic() - before;
    const auto* const instance = b.refusals.empty() ? vm_.lean.instance(rs.root) : nullptr;
    if (instance)
        for (const lean::Body& body : instance->compiled->code().bodies)
            ++b.refusals[std::string(lean::text(body.refusal))];
}

void Replayer::process(Record& r) {
    frame_record(r);
    process_record(r);
    settle_within(r.seq);
    if (const auto it = roots_.find(r.root); it != roots_.end())
        chain_restart(it->second);
    if (r.in == "-")
        ran_ = true;  // the manager's loop goes on (frames.cpp)
}

void Replayer::process_record(Record& r) {
    ++s_.records;
    max_seq_ = std::max(max_seq_, r.seq);
    auto it = roots_.find(r.root);
    if (it == roots_.end()) {
        problem("record of root " + std::to_string(r.root) + " before its root line");
        return;
    }
    RootState& rs = it->second;
    if (rs.dropped)
        problem("record of dropped root " + std::to_string(r.root));
    frame_start(r);

    bool comparable = true;
    const auto not_comparable = [&comparable](std::uint64_t& count) {
        ++count;
        comparable = false;
    };
    if (r.broken)
        not_comparable(s_.nc_break);
    if (r.edited)
        not_comparable(s_.nc_edited);
    if (r.end_dash)
        not_comparable(s_.nc_end_dash);
    if (rs.finished)
        not_comparable(s_.nc_after_final);
    if (std::any_of(r.calls.begin(), r.calls.end(), [](const Call& c) { return c.block < 0; }))
        not_comparable(s_.nc_call_outside);
    if (r.in != "-")
        not_comparable(s_.nc_nested);
    if (rs.finished && !r.broken)
        problem(where(r) + ": a record after the root's final without a break");

    std::map<std::uint32_t, Bytes> before_x;  // item -> its value before this record's x line
    if (r.has_struct) {
        ++(r.rewrite ? s_.struct_rewrite : s_.struct_first);
        const std::optional<std::uint32_t> placeholder = placeholder_state(rs.id);
        install(r, it->first, rs);
        rs.kinds.clear();
        rs.expected.clear();
        for (MirrorItem& item : r.mirror) {
            rs.kinds.push_back(item.kind);
            rs.expected.push_back(std::move(item.value));
        }
        rs.known = true;
        rs.synced = rs.installed;  // pass 0 loaded exactly this mirror
        if (placeholder)
            first_mirror_check(*placeholder, rs);
        pending_check(rs);
    } else if (!rs.known) {
        if (!r.broken)
            problem(where(r) + ": changes without a known start state");
        return;
    } else {
        for (const Change& ch : r.x) {
            if (ch.item >= rs.expected.size())
                continue;  // apply reports it
            // The file's own count of x lines that only clear EXECUTEDLASTFRAME.
            const std::uint32_t was = u32_at(rs.expected[ch.item], 0);
            if (rs.kinds[ch.item] == 0 && ch.value.size() == 4 &&
                (was ^ u32_at(ch.value, 0)) == pg::behavior_flags::ExecutedLastFrame &&
                (was & pg::behavior_flags::ExecutedLastFrame) != 0)
                ++s_.ff_pure_clear_lines;
            before_x.emplace(ch.item, rs.expected[ch.item]);
        }
        if (!apply(rs.expected, r.x)) {
            rs.known = false;
            rs.synced = false;
            return;
        }
    }
    if (comparable && !rs.installed)
        not_comparable(s_.nc_no_program);

    if (comparable) {
        replay(r, rs, before_x);
        return;
    }
    rs.synced = false;
    if (r.broken) {
        rs.known = false;  // the next record starts with a full structure and mirror
        return;
    }
    bool ok = true;
    for (const Call& c : r.calls)
        ok = apply(rs.expected, c.changes) && ok;
    ok = apply(rs.expected, r.p) && ok;
    rs.known = ok;
}

void Replayer::run() {
    if (!next() || line_ != "reck2-oracle-trace\t1") {
        problem("not an oracle trace of format 1");
        return;
    }
    read_lines([] { return false; });
    if (given_up_)
        return;
    if (!ended_)
        problem("no endtrace line: the file is not complete");
    s_.frames.pending_never += pending_.size();
    settle_within(std::nullopt);
    s_.vm_entries = vm_.module.entry_count();
    s_.vm_objects = vm_.objects.size();
}

void Replayer::read_lines(const std::function<bool()>& done) {
    while (!given_up_ && !done() && next()) {
        if (line_.empty())
            continue;
        const std::vector<std::string_view> parts = split(line_, '\t');
        const std::string_view tag = parts[0];
        if (tag != "x")
            tail_root_ = -1;
        if (stage_ == Stage::Opening && !opening_line(parts)) {
            again_ = true;  // it comes after what the manager does first, or in the course of the pass
            open_pass();
            continue;
        }
        if (tag == "switch" || tag == "env") {
            // Recorded for the reader; the exporter only runs with both switches 0.
        } else if (tag == "sort") {
            if (parts.size() < 2 || parts[1] != "original")
                problem("the trace was not made with Ballanced's own sort");
        } else if (tag == "max_iteration") {
            std::int32_t v = 0;
            if (parts.size() != 2 || !dec(parts[1], v)) {
                problem("bad max_iteration line");
                continue;
            }
            limits_.emplace_back(max_seq_, v);
            ++s_.max_iteration_lines;
            s_.max_iteration = v;
        } else if (tag == "type") {
            pg::Guid g;
            Fields f = fields(parts, 2);
            if (parts.size() < 2 || !guid(parts[1], g) || !f.ok) {
                problem("bad type line");
                continue;
            }
            TypeLine& type = types_[{g.d1, g.d2}];
            type.opaque = f.get("opaque") == "1";
            dec(f.get("size"), type.size);
            check_type(g, f);
        } else if (tag == "root") {
            std::int32_t n = 0;
            std::uint32_t id = 0;
            Fields f = fields(parts, 2);
            if (parts.size() < 3 || !dec(parts[1], n) || roots_.count(n) || !dec(f.get("id"), id)) {
                problem("bad or repeated root line");
                continue;
            }
            roots_[n].id = id;
            // The name only labels the time table: a NULL or unreadable one stays empty.
            program::Name root_name;
            if (name(f.get("name"), root_name) && root_name)
                roots_[n].name = std::move(*root_name);
            root_of_id_[id] = n;
            ++s_.roots;
        } else if (tag == "exec") {
            Record r;
            if (!read_record(parts, r)) {
                given_up_ = true;
                break;
            }
            process(r);
        } else if (tag == "drop") {
            std::int32_t n = 0;
            ++s_.drops;
            if (parts.size() >= 2 && dec(parts[1], n) && roots_.count(n)) {
                roots_[n].dropped = true;
                release(roots_[n]);
            } else {
                problem("bad drop line");
            }
        } else if (tag == "untraced") {
            ++s_.untraced;
        } else if (tag == "tail") {
            std::int32_t n = 0;
            if (parts.size() != 2 || !dec(parts[1], n) || !roots_.count(n))
                problem("bad tail line");
            else
                tail_root_ = n;
        } else if (tag == "x") {
            Change ch;
            if (tail_root_ < 0 || parts.size() != 3 || !dec(parts[1], ch.item) || !bytes(parts[2], ch.value)) {
                problem("an x line outside a record or tail");
                continue;
            }
            RootState& rs = roots_[tail_root_];
            if (rs.known && !apply(rs.expected, {ch}))
                rs.known = false;
            rs.synced = false;
        } else if (tag == "final") {
            std::int32_t n = 0;
            if (parts.size() != 3 || !dec(parts[1], n) || !roots_.count(n)) {
                problem("bad final line");
                continue;
            }
            RootState& rs = roots_[n];
            if (rs.finished || rs.dropped)
                problem("second final, or the final of a dropped root " + std::to_string(n));
            rs.finished = true;
            if (parts[2] == "gone")
                ++gone_;
            // gone: ~CKBehavior destroyed the script and what it holds; last:
            // its CK_ID went to another object (or the trace ends). Either way
            // its objects leave the VM.
            if (parts[2] == "gone" || parts[2] == "last")
                release(rs);
            if (parts[2] == "none") {
                ++s_.finals_none;
                continue;
            }
            const bool alive = parts[2] == "alive";  // parts goes stale when the mirror is read
            std::vector<MirrorItem> closing;
            if (!next() || !read_mirror(closing)) {
                given_up_ = true;
                break;
            }
            ++s_.finals;
            if (!rs.known) {
                problem("pass 1, root " + std::to_string(n) + ": no known state to compare with its closing mirror");
                continue;
            }
            if (alive)
                chain_close(rs, closing);
            std::size_t first = 0;
            while (first < closing.size() && first < rs.expected.size() && closing[first].kind == rs.kinds[first] &&
                   closing[first].value == rs.expected[first])
                ++first;
            if (first == closing.size() && first == rs.expected.size())
                ++s_.finals_ok;
            else
                problem("pass 1, root " + std::to_string(n) + ": the closing mirror differs at item " +
                        std::to_string(first));
        } else if (tag == "stats") {
            Fields f = fields(parts, 1);
            const std::pair<const char*, std::uint64_t> want[] = {
                {"roots", s_.roots},   {"execs", s_.records},  {"calls", s_.calls},
                {"rewrites", s_.struct_rewrite}, {"breaks", s_.nc_break}, {"edited", s_.nc_edited},
                {"drops", s_.drops},   {"gone", gone_},        {"untraced", s_.untraced},
            };
            for (const auto& [key, have] : want) {
                std::int64_t v = 0;
                if (!dec(f.get(key), v) || static_cast<std::uint64_t>(v) != have)
                    problem(std::string("stats ") + key + " does not match the file");
            }
            // Keys a newer exporter adds (H10a): checked when present.
            const Summary::Frames& fr = s_.frames;
            const std::pair<const char*, std::uint64_t> frame_keys[] = {
                {"frames", fr.frames}, {"flags", fr.flags}, {"objnext", fr.objnext},
                {"sends", fr.sends},   {"delivers", fr.delivers},
            };
            for (const auto& [key, have] : frame_keys) {
                std::int64_t v = 0;
                if (const std::optional<std::string_view> got = f.find(key);
                    got && (!dec(*got, v) || static_cast<std::uint64_t>(v) != have))
                    problem(std::string("stats ") + key + " does not match the file");
            }
        } else if (tag == "endtrace") {
            ended_ = true;
        } else if (!frame_line(parts)) {
            problem("unknown line: " + std::string(tag));
        }
    }
}

Summary replay(std::istream& in, const Options& options, std::size_t max_listed) {
    Summary s;
    // Only the sort of the original game can be compared with Ballanced
    // (n1-core.md S7b): with another, equal priorities may sit in another order
    // after an edit. The replay itself installs every list as stored and sorts
    // nothing, but a build that is not the original is not what this compares.
    if (program::sort_option_name() != "original") {
        s.refused = true;
        s.refusal = "refused: built with RECK2_SORT=" + std::string(program::sort_option_name()) +
                    "; only \"original\" can be compared with Ballanced";
        return s;
    }
    RealKernels real;
    if (options.kernels)
        real.use_block_kernels();
    for (const RealKernel& k : real.kernels())
        s.real.push_back({k.name, k.guid.d1, k.guid.d2, k.version});
    s.signed_calls.resize(lean::block_table().size());
    reference::GraphInterpreter reference(real.vm().interp);
    if (options.reference) {
        real.vm().interp.set_graph_executor(&reference);
        real.vm().store.set_listener(nullptr);  // a graph's lists are the store's own then
    }
    real.vm().lean.set_check(options.check);
    real.vm().lean.set_leave_every(options.leave_every);
    if (options.time) {
        s.times.emplace();
        Replayer::measure_clock(*s.times);
    }
    Replayer(in, s, max_listed, real, options).run();
    s.reference_executes = reference.executes();
    if (!options.reference) {
        const vm::Vm& vm = real.vm();
        s.lean = vm.lean.counts();
        s.lean_executes = vm.lean.executes();
        s.lean_calls = vm.lean.calls();
        s.compiles = vm.cache.compiles();
        s.cache_hits = vm.cache.hits();
        if (s.lean->disagreements > 0) {
            ++s.problem_count;
            s.problems.push_back("check mode: " + std::to_string(s.lean->disagreements) +
                                 " disagreements between an instance and its graph that nobody notified");
        }
    }
    s.block_kernels = real.block_kernels();
    if (s.block_kernels.stale > 0) {
        ++s.problem_count;
        s.problems.push_back("kernels: " + std::to_string(s.block_kernels.stale) + " tables unlike ones made anew");
    }
    if (options.time)
        *options.time << format_times(s);
    return s;
}

std::string format(const Summary& s) {
    if (s.refused)
        return s.refusal + "\nRESULT: REFUSED\n";
    std::string out;
    char buf[512];
    const auto line = [&out, &buf](const char* fmt, auto... args) {
        std::snprintf(buf, sizeof buf, fmt, args...);
        out += buf;
        out += '\n';
    };
    using ull = unsigned long long;
    line("file: %llu roots, %llu execution records, %llu block calls, max_iteration %lld (%llu line(s))",
         ull(s.roots), ull(s.records), ull(s.calls), static_cast<long long>(s.max_iteration),
         ull(s.max_iteration_lines));
    line("pass 0: %llu structure blocks (%llu first, %llu rewrite), %llu pass", ull(s.struct_first + s.struct_rewrite),
         ull(s.struct_first), ull(s.struct_rewrite), ull(s.struct_ok));
    line("pass 1: %llu closing mirrors, %llu equal to the applied records; %llu final none", ull(s.finals),
         ull(s.finals_ok), ull(s.finals_none));
    line("pass 2: %llu records replayed, %llu same, %llu different; %llu block calls checked in order",
         ull(s.comparable), ull(s.same), ull(s.diff_records), ull(s.calls_checked));
    line("  differences: wrong block %llu, missing calls %llu, extra calls %llu, Execute return %llu, "
         "mirror %llu records (%llu items)",
         ull(s.diff_wrong_block), ull(s.diff_missing_calls), ull(s.diff_extra_calls), ull(s.diff_end_value),
         ull(s.diff_mirror), ull(s.diff_items));
    line("  start: %llu records held otherwise in the store at their start (%llu items)", ull(s.diff_start),
         ull(s.diff_start_items));
    line("not compared: break %llu, edited %llu, end - %llu, after final %llu, call -1 %llu, nested in= %llu, "
         "no program %llu; drop %llu, untraced %llu",
         ull(s.nc_break), ull(s.nc_edited), ull(s.nc_end_dash), ull(s.nc_after_final), ull(s.nc_call_outside),
         ull(s.nc_nested), ull(s.nc_no_program), ull(s.drops), ull(s.untraced));
    line("vm: %llu entry numbers, %llu objects in the table at the end; %llu other roots' mirrors unchanged by "
         "an install; %llu shared walk entries, %llu references to another root's walk entry, %llu floating objects "
         "adopted by a walk; %llu releases, %llu entries freed",
         ull(s.vm_entries), ull(s.vm_objects), ull(s.mirrors_kept), ull(s.shared_entries), ull(s.cross_root_refs),
         ull(s.floating_adopted), ull(s.releases), ull(s.entries_freed));
    std::string by_kind;
    for (std::size_t k = 0; k < 11; ++k) {
        if (s.x_not_predicted_by_kind[k] == 0)
            continue;
        std::snprintf(buf, sizeof buf, "%s%zu:%llu", by_kind.empty() ? "" : " ", k, ull(s.x_not_predicted_by_kind[k]));
        by_kind += buf;
    }
    line("x lines: %llu already in the store, %llu not predicted (by item kind: %s), %llu not classified",
         ull(s.x_in_store), ull(s.x_not_predicted), by_kind.empty() ? "-" : by_kind.c_str(), ull(s.x_unclassified));
    line("frame flags: %llu frame starts; EXECUTEDLASTFRAME cleared by CK: %llu predicted; start differences: "
         "missed %llu, carried %llu, set outside a record %llu, set only in the store %llu",
         ull(s.frame_starts), ull(s.ff_predicted), ull(s.ff_missed), ull(s.ff_carried), ull(s.ff_set_outside),
         ull(s.ff_store_only));
    line("frame flags: not checked: %llu records starting from a structure block, %llu loaded whole; %llu x lines "
         "in the file only clear the bit",
         ull(s.ff_struct_records), ull(s.ff_unchecked_records), ull(s.ff_pure_clear_lines));
    line("data: %llu delayed links in structures; %llu replayed records end with a delayed link in flight, %llu with "
         "a non-empty iterator stack",
         ull(s.delayed_links), ull(s.records_delayed_list), ull(s.records_stack_left));
    line("data: %llu block returns other than 0/1, %llu Execute returns other than 0, %llu function blocks without "
         "a function, %llu references outside the walk (%llu to a class built as NULL); %llu references read back "
         "in pass 0, %llu entries checked against the object table",
         ull(s.calls_other_ret), ull(s.end_nonzero), ull(s.fn_none_blocks), ull(s.outside_refs),
         ull(s.outside_refs_unbuilt), ull(s.refs_read_back), ull(s.table_entries_checked));
    // Built as std::string: a line with every gate reason outgrows buf.
    std::uint64_t real_different = 0;
    for (const Summary::Real& r : s.real) {
        std::snprintf(buf, sizeof buf, "%08x:%08x version %x", r.guid1, r.guid2, r.version);
        std::string text = "real: \"" + r.name + "\" " + buf + ": " + std::to_string(r.calls) + " replayed calls, " +
                           std::to_string(r.run) + " run real, " + std::to_string(r.same) + " same, " +
                           std::to_string(r.run - r.same) + " different; kept on the replay kernel: ";
        for (std::size_t g = 0; g < static_cast<std::size_t>(Gate::Count); ++g)
            text += std::string(g ? ", " : "") + gate_name(static_cast<Gate>(g)) + " " + std::to_string(r.gated[g]);
        out += text + '\n';
        text.clear();
        for (const auto& [name, counts] : r.functions)  // the functions its row names (an unnamed one: none)
            if (!name.empty())
                text += " " + name + " " + std::to_string(counts.first) + " run, " + std::to_string(counts.second) +
                        " same;";
        if (!text.empty())
            out += "  run real by function:" + text + '\n';
        real_different += r.run - r.same;
    }
    if (!s.real.empty()) {
        line("real: %llu replayed calls of prototypes without a real kernel; %llu real calls differ from their record",
             ull(s.real_not_listed), ull(real_different));
        line("load: %llu blocks bound and sent CKM_BEHAVIORLOAD (%llu bindings failed); fn as the line %llu, not "
             "%llu; callback and mask as the line %llu, not %llu; %llu parameter types changed by the callbacks; "
             "%llu blocks keep state the trace does not record, %llu lost it",
             ull(s.loads), ull(s.loads_failed), ull(s.fn_same), ull(s.fn_differ), ull(s.callback_same),
             ull(s.callback_differ), ull(s.callback_retypes), ull(s.own_state), ull(s.own_state_lost));
        std::string real_ops;
        for (const auto& [name, count] : s.ops_real)
            real_ops += " " + name + " " + std::to_string(count) + ";";
        line("ops: %llu operations bound to the playback function, %llu to none, %llu met again with another GUID or "
             "types; in real calls %llu playback evaluations, %llu operation outputs changed as the record "
             "(explained by a fetch; %llu by a real operation function), %llu not (unexplained)",
             ull(s.ops_played), ull(s.ops_none), ull(s.ops_changed), ull(s.op_evaluations),
             ull(s.op_changes_explained), ull(s.op_changes_real), ull(s.op_changes_unexplained));
        out += "ops: bound to a real operation function:" + (real_ops.empty() ? std::string(" none") : real_ops) + '\n';
        line("real: %llu handle checks (after every edit and around every real call), %llu differed; calls equal "
             "to their record changed %llu items of other entries in the mirror, and %llu parameters outside the "
             "walk (%llu in another live root's walk, %llu in none)",
             ull(s.field_checks), ull(s.field_differing), ull(s.propagated_items),
             ull(s.outside_other_root + s.outside_untraced), ull(s.outside_other_root), ull(s.outside_untraced));
        line("real: the real calls took %llu call-time values from s lines (%llu in another live root's walk equal "
             "to the store's value, %llu not; %llu outside every walk); %llu owners given last frame messages; "
             "%llu calls with a frame time of their own; %llu blocks' own state rebuilt by a second load message",
             ull(s.reads_other_root_same + s.reads_other_root_differ + s.reads_untraced),
             ull(s.reads_other_root_same), ull(s.reads_other_root_differ), ull(s.reads_untraced),
             ull(s.messages_given), ull(s.call_times), ull(s.own_state_rebuilt));
    }
    if (s.type_lines) {
        std::string names;
        for (const std::string& n : s.types_not_builtin)
            names += (names.empty() ? "\"" : ", \"") + n + "\"";
        out += "types: " + std::to_string(s.type_lines) + " type lines: " + std::to_string(s.types_same) +
               " equal CK's own, " + std::to_string(s.types_differ) + " differ; " +
               std::to_string(s.types_not_builtin.size()) + " not CK's own (registered by a plug-in)" +
               (names.empty() ? std::string() : ": " + names) + '\n';
        if (s.type_index_same + s.type_index_differ)
            line("types: CK's type index on %llu lines of registered types: %llu equal the registry's, %llu differ",
                 ull(s.type_index_same + s.type_index_differ), ull(s.type_index_same), ull(s.type_index_differ));
    }
    if (const Summary::Frames& f = s.frames; f.frames > 0) {
        line("frames: %llu frame, %llu pass, %llu order, %llu endframe lines; %llu objects and %llu scripts lines; "
             "records with in=-: %llu in a pass, %llu after a frame (the host), %llu elsewhere",
             ull(f.frames), ull(f.passes), ull(f.orders), ull(f.ends), ull(f.objects_lines), ull(f.scripts_lines),
             ull(f.pass_records), ull(f.host_records), ull(f.other_records));
        line("frames: order lines equal to the pass's records %llu, not %llu; following the object and script lists "
             "%llu, not %llu; next= equal to the objnext lines %llu, not %llu; object list as next= changes it %llu, "
             "not %llu",
             ull(f.order_same), ull(f.order_differ), ull(f.order_in_lists), ull(f.order_not_in_lists),
             ull(f.table_same), ull(f.table_differ), ull(f.list_same), ull(f.list_differ));
        std::string causes;
        for (const auto& [cause, n] : f.flag_causes)
            causes += " " + cause + " " + std::to_string(n) + ";";
        line("frames: %llu flag lines (by write and part of the frame:%s) %llu objnext, %llu send, %llu deliver lines",
             ull(f.flags), causes.empty() ? " none;" : causes.c_str(), ull(f.objnext), ull(f.sends), ull(f.delivers));
        line("frames: flag lines on a live walk in step with its state %llu, after a write no line records %llu; on a "
             "root whose state is not known %llu; bits a flag line wrote missing at the next start or the close %llu "
             "(%llu items checked at the close)",
             ull(f.flag_chained), ull(f.flag_gap), ull(f.flag_unknown), ull(f.flag_contradicted), ull(f.flag_closed));
        line("frames: flag lines on no live walk %llu: the object's first mirror has the state bits the last one left "
             "%llu, not %llu; %llu objects never in a mirror as a behaviour or IO",
             ull(f.flag_outside), ull(f.pending_same), ull(f.pending_differ), ull(f.pending_never));
        line("frames: x lines of kinds 0-2 at the starts checked %llu: explained by flag lines and the frame start "
             "%llu, after an activation with reset %llu, not explained %llu (kind 0: %llu, 1: %llu, 2: %llu)",
             ull(f.x_lines), ull(f.x_explained), ull(f.x_after_reset), ull(f.x_unexplained),
             ull(f.x_unexplained_by_kind[0]), ull(f.x_unexplained_by_kind[1]), ull(f.x_unexplained_by_kind[2]));
        line("driven: predicted by the behaviour manager: next= %llu, not %llu; object list after a pass %llu, not "
             "%llu (%llu lists no hook records adopted); activation passes %llu scripts, not %llu passes; order lines "
             "%llu, not %llu",
             ull(f.table_predicted), ull(f.table_not_predicted), ull(f.list_predicted), ull(f.list_not_predicted),
             ull(f.list_adopted), ull(f.activation_predicted), ull(f.activation_not_predicted),
             ull(f.order_predicted), ull(f.order_not_predicted));
        line("driven: rules fired: %llu objects added, %llu removed, %llu sorts (%llu put ties otherwise than a "
             "stable sort), %llu EXECUTEDLASTFRAME bits ResetExecutionTime cleared; activation pass: %llu resets (%llu "
             "of placeholders), %llu activations, %llu deactivations; %llu scripts run by the loop, %llu "
             "RemoveObjectNextFrame lines of the loop",
             ull(f.added), ull(f.removed), ull(f.sorts), ull(f.sorts_ties_moved), ull(f.reset_time_bits),
             ull(f.resets), ull(f.placeholder_resets), ull(f.activations), ull(f.deactivations), ull(f.scripts_run),
             ull(f.own_removals));
        std::set<std::string> writes;
        for (const auto* m : {&f.inputs_same, &f.inputs_gap, &f.inputs_after})
            for (const auto& [w, n] : *m)
                writes.insert(w);
        std::string inputs;
        const auto get = [](const std::map<std::string, std::uint64_t>& m, const std::string& k) {
            const auto it = m.find(k);
            return it != m.end() ? it->second : 0;
        };
        for (const std::string& w : writes)
            inputs += " " + w + " " + std::to_string(get(f.inputs_same, w)) + "/" + std::to_string(get(f.inputs_gap, w)) +
                      "/" + std::to_string(get(f.inputs_after, w)) + ";";
        line("driven: inputs by write (in step/gap/after not as applied):%s %llu on objects without an entry; "
             "writes no line records before an activation pass: %llu lines' before, %llu scripts without a line",
             inputs.empty() ? " none;" : inputs.c_str(), ull(f.inputs_no_entry), ull(f.activation_gaps),
             ull(f.activation_unlined));
        line("driven: %llu placeholders for scripts not shown yet; first mirrors with the state the driving left %llu, "
             "not %llu",
             ull(f.placeholders), ull(f.first_mirror_same), ull(f.first_mirror_differ));
    }
    if (const BlockKernels& k = s.block_kernels; k.filled > 0)
        line("kernels: %llu real calls run by a kernel, %llu by their own function; %llu address tables made, %llu taken "
             "away, %llu found stale",
             ull(k.runs), ull(k.ordinary), ull(k.filled), ull(k.taken), ull(k.stale));
    if (s.lean) {
        const lean::Counts& c = *s.lean;
        line("lean: graph Executes: %llu on lean code (%llu of them from outside a graph), %llu in the reference "
             "interpreter",
             ull(s.lean_executes), ull(c.executes), ull(s.reference_executes));
        line("lean: instances made: %llu at the end of a structure block, %llu before a pass, %llu at an Execute that "
             "found none, %llu to go on after a stop; %llu taken out by a notification; cache: %llu compiled, %llu found; check mode "
             "disagreements %llu",
             ull(s.made_at_blocks), ull(c.batch - s.made_at_blocks), ull(c.on_the_spot), ull(c.stops), ull(c.taken_out), ull(s.compiles), ull(s.cache_hits),
             ull(c.disagreements));
        line("lean: block calls: %llu, %llu of them out of a body that an engine makes by the block's kernel",
             ull(s.lean_calls.ordinary), ull(s.lean_calls.without));
        // Bodies: a line for all roots, and one for each with less than 98 %.
        Summary::Bodies all;
        const auto bodies = [&line](const char* what, const Summary::Bodies& b) {
            const lean::Generic& g = b.generic;
            const std::uint64_t generic = g.executes();
            std::string refusals;
            for (const auto& [reason, n] : b.refusals)
                refusals += ", " + std::to_string(n) + " " + reason;
            line("lean: bodies, %s: %llu executions, %llu graph Executes, %.2f %% from start to end in a body; %llu looks; "
                 "generic: %llu not ready, %llu refused, %llu called by generic code, %llu written out; graphs%s",
                 what, ull(b.executions), ull(b.executes),
                 b.executes ? 100.0 - 100.0 * static_cast<double>(generic) / static_cast<double>(b.executes) : 0.0,
                 ull(g.looks), ull(g.not_ready), ull(g.refused), ull(g.called), ull(g.written_out), refusals.c_str());
            return b.executes != 0 && static_cast<double>(generic) > 0.02 * static_cast<double>(b.executes);
        };
        for (const auto& [n, b] : s.bodies) {
            all.executions += b.executions;
            all.executes += b.executes;
            all.generic += b.generic;
            for (const auto& [reason, k] : b.refusals)
                all.refusals[reason] += k;
        }
        bodies("all roots", all);
        for (const auto& [n, b] : s.bodies) {
            const std::string before = out;
            if (!bodies(("root " + std::to_string(n) + " " + b.name).c_str(), b))
                out = before;
        }
        if (s.not_compared > 0)
            line("lean: %llu replayed records not compared", ull(s.not_compared));
        for (std::size_t k = 0; k < s.signed_calls.size(); ++k) {
            if (!lean::block_table()[k].is(lean::block::Local))
                continue;
            const Summary::Signed& n = s.signed_calls[k];
            line("lean: signature %s: %llu local calls, %llu c lines, %llu outside the block's reach",
                 lean::block_table()[k].name, ull(n.calls), ull(n.changes), ull(n.outside));
        }
        line("lean: outcomes against the block table: %llu calls with a row, %llu outputs opened", ull(s.outcomes),
             ull(s.opened));
        std::string within;
        const char* places[] = {"local calls", "other calls", "no call", "calls not replayed"};
        for (std::size_t w = 0; w < Summary::WithinCount; ++w) {
            const auto& n = s.within[w];
            within += (w ? "; " : "") + std::string(places[w]) + " " + std::to_string(n[Summary::FrameFlag]) + "/" +
                      std::to_string(n[Summary::FrameSend]) + "/" + std::to_string(n[Summary::FrameObjnext]);
        }
        line("lean: frame lines with in= a record (flag/send/objnext) by where they fell: %s", within.c_str());
        std::uint64_t reaches = 0;
        for (const auto& [g, n] : s.operations)
            reaches += n;
        line("lean: operations reached by calls with a row: %llu distinct, %llu reaches, %llu not told; %llu calls "
             "with a row opaque by the operations they reach",
             ull(s.operations.size()), ull(reaches), ull(s.operations_untold), ull(s.opaque_by_operations));
        for (const auto& [g, n] : s.operations)
            line("lean: operation %08x:%08x reached %llu times%s", g.first, g.second, ull(n),
                 lean::reads_script_state({g.first, g.second}) ? " (reads behaviour or script state)" : "");
    }
    for (const std::string& p : s.problems)
        out += "problem: " + p + '\n';
    if (s.problem_count > s.problems.size())
        line("problem: ... %llu more", ull(s.problem_count - s.problems.size()));
    for (const std::string& d : s.differences)
        out += "difference: " + d + '\n';
    if (s.diff_records > s.differences.size())
        line("difference: ... (%llu records differ)", ull(s.diff_records));
    out += s.problem_count                              ? "RESULT: PROBLEMS\n"
           : s.diff_records || s.frames.differences ? "RESULT: DIFFERENCES\n"
                                                    : "RESULT: ZERO-DIFFERENCES\n";
    return out;
}

}  // namespace reck2::oracle
