#include "replay.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "reck2/interp/interpreter.hpp"
#include "reck2/interp/kernel.hpp"
#include "reck2/program/program.hpp"
#include "reck2/program/sort.hpp"
#include "reck2/state/mirror.hpp"
#include "reck2/state/store.hpp"
#include "reck2/value/types.hpp"

namespace reck2::oracle {

namespace {

namespace pg = reck2::program;
using Bytes = std::vector<std::uint8_t>;

// Host numbers in program::Kernel. Blocks with fn=host get the replay kernel
// under HostReplay; callbacks named "host" get HostCallback, which nothing
// registers (the scheduler never runs callbacks).
constexpr std::uint32_t HostReplay = 1;
constexpr std::uint32_t HostCallback = 2;

// Mirror item kinds whose value is a parameter value (graph-bytecode.md 8.2).
bool is_value_kind(int kind) {
    return kind == 3 || kind == 4 || kind == 6;
}

// --- reading fields (oracle-trace.md section 2) ------------------------------

std::vector<std::string_view> split(std::string_view s, char sep) {
    std::vector<std::string_view> out;
    std::size_t start = 0;
    for (;;) {
        const std::size_t at = s.find(sep, start);
        out.push_back(s.substr(start, at == std::string_view::npos ? std::string_view::npos : at - start));
        if (at == std::string_view::npos)
            return out;
        start = at + 1;
    }
}

template <typename T>
bool parse_num(std::string_view s, T& out, int base) {
    const char* end = s.data() + s.size();
    const auto [p, ec] = std::from_chars(s.data(), end, out, base);
    return !s.empty() && ec == std::errc() && p == end;
}

bool dec(std::string_view s, std::uint32_t& out) { return parse_num(s, out, 10); }
bool dec(std::string_view s, std::int32_t& out) { return parse_num(s, out, 10); }
bool dec(std::string_view s, std::int64_t& out) { return parse_num(s, out, 10); }
bool hex(std::string_view s, std::uint32_t& out) { return parse_num(s, out, 16); }

// A return value: an int written as hex of its 32 bits.
bool hex_int(std::string_view s, std::int32_t& out) {
    std::uint32_t u = 0;
    if (!hex(s, u))
        return false;
    out = static_cast<std::int32_t>(u);
    return true;
}

bool guid(std::string_view s, pg::Guid& out) {
    const std::size_t colon = s.find(':');
    return colon != std::string_view::npos && hex(s.substr(0, colon), out.d1) && hex(s.substr(colon + 1), out.d2);
}

int hex_digit(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

// A value: lowercase hex bytes, "-" for none.
bool bytes(std::string_view s, Bytes& out) {
    out.clear();
    if (s == "-")
        return true;
    if (s.empty() || s.size() % 2 != 0)
        return false;
    for (std::size_t i = 0; i < s.size(); i += 2) {
        const int hi = hex_digit(s[i]);
        const int lo = hex_digit(s[i + 1]);
        if (hi < 0 || lo < 0)
            return false;
        out.push_back(static_cast<std::uint8_t>(hi * 16 + lo));
    }
    return true;
}

// A name: "-" for NULL, else quoted with %XX escapes.
bool name(std::string_view s, pg::Name& out) {
    if (s == "-") {
        out.reset();
        return true;
    }
    if (s.size() < 2 || s.front() != '"' || s.back() != '"')
        return false;
    std::string text;
    for (std::size_t i = 1; i + 1 < s.size(); ++i) {
        if (s[i] != '%') {
            text += s[i];
            continue;
        }
        if (i + 3 >= s.size() || hex_digit(s[i + 1]) < 0 || hex_digit(s[i + 2]) < 0)
            return false;
        text += static_cast<char>(hex_digit(s[i + 1]) * 16 + hex_digit(s[i + 2]));
        i += 2;
    }
    out = std::move(text);
    return true;
}

std::string hex_text(std::span<const std::uint8_t> v) {
    if (v.empty())
        return "-";
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (std::uint8_t b : v) {
        out += digits[b >> 4];
        out += digits[b & 15];
    }
    return out;
}

std::uint32_t u32_at(std::span<const std::uint8_t> v, std::size_t pos) {
    std::uint32_t x = 0;
    for (std::size_t i = 0; i < 4 && pos + i < v.size(); ++i)
        x |= static_cast<std::uint32_t>(v[pos + i]) << (8 * i);
    return x;
}

// The key=value fields of a line, from position `from`, in their fixed order.
struct Fields {
    std::vector<std::pair<std::string_view, std::string_view>> kv;
    bool ok = true;

    std::string_view get(std::string_view key) {
        for (const auto& [k, v] : kv)
            if (k == key)
                return v;
        ok = false;
        return {};
    }
};

Fields fields(const std::vector<std::string_view>& parts, std::size_t from) {
    Fields f;
    for (std::size_t i = from; i < parts.size(); ++i) {
        const std::size_t eq = parts[i].find('=');
        if (eq == std::string_view::npos) {
            f.ok = false;
            continue;
        }
        f.kv.emplace_back(parts[i].substr(0, eq), parts[i].substr(eq + 1));
    }
    return f;
}

// --- the record model ----------------------------------------------------------

struct Change {
    std::uint32_t item = 0;
    Bytes value;
};

struct MirrorItem {
    int kind = 0;
    Bytes value;
};

struct Call {
    std::int32_t block = -1;  // flags item of the block; -1: outside the walk
    std::int32_t ret = 0;
    std::vector<Change> changes;
};

struct Record {
    int root = -1;
    std::int64_t number = 0;
    std::int64_t seq = 0;
    std::string in;
    bool has_struct = false;
    bool rewrite = false;
    std::vector<std::string> struct_lines;
    std::vector<MirrorItem> mirror;
    std::vector<Change> x;
    std::vector<Call> calls;
    std::vector<Change> p;
    bool broken = false;
    bool edited = false;
    bool end_dash = false;
    std::int32_t end_value = 0;
};

// --- a root's program and state, built from one structure block ----------------

struct Script {
    pg::Module m;
    state::Store store;
    pg::BehaviorId root;
    std::vector<state::ItemRef> items;     // walk(m, root)
    std::vector<bool> opaque;              // per item: an opaque parameter type (oracle-trace.md 4.1)
    std::vector<std::int32_t> flags_item;  // per entry number: its BehaviorFlags item, -1 for none
    interp::KernelRegistry kernels;
};

// The entry kind a CK class stands for, for objects outside the walk (X
// lines). A class no entry kind stands for gives nullopt.
std::optional<pg::Kind> kind_of_class(std::uint32_t cls) {
    switch (cls) {  // CKDefines.h CKCID_*
    case 2: return pg::Kind::ParamIn;     // PARAMETERIN
    case 3: return pg::Kind::Param;       // PARAMETEROUT
    case 4: return pg::Kind::Operation;   // PARAMETEROPERATION
    case 6: return pg::Kind::Link;        // BEHAVIORLINK
    case 8: return pg::Kind::Behavior;    // BEHAVIOR
    case 9: return pg::Kind::Io;          // BEHAVIORIO
    case 45: return pg::Kind::Param;      // PARAMETERLOCAL
    case 46: return pg::Kind::Param;      // PARAMETER (a free parameter: no destinations, like a local)
    default: return std::nullopt;
    }
}

// An entry outside the walk: only its name and CK_ID are known.
template <typename T>
T floating(const pg::Name& nm, std::uint32_t id) {
    T e;
    e.name = nm;
    e.object_id = id;
    return e;
}

template <pg::Kind K>
pg::Id<K> typed(pg::Ref r) {
    return pg::Id<K>{r.index, r.generation};
}

// Builds the program of one structure block (oracle-trace.md 4.3). Structure
// entry #n becomes entry number n, so every list goes in exactly as CK held
// it; no edit operation runs, so nothing is re-sorted. The objects outside
// the walk (X lines) take the next numbers as floating entries of their kind,
// with no state; then the prototype imports; then one freed number standing
// for a target CK_ID that no longer names an object ("stale").
class Builder {
public:
    Builder(const std::map<std::pair<std::uint32_t, std::uint32_t>, bool>& types, Summary& s,
            const interp::KernelFn& kernel)
        : types_(types), s_(s), kernel_(kernel) {}

    std::unique_ptr<Script> build(const std::vector<std::string>& text, std::string& error);

private:
    bool fail(std::string why) {
        if (error_.empty())
            error_ = std::move(why);
        return false;
    }
    pg::Ref ref(std::string_view t);
    template <pg::Kind K>
    std::vector<pg::Id<K>> list(std::string_view t);
    pg::PrototypeId proto(pg::Guid g, std::uint32_t ver) const;
    bool add(std::size_t n, const std::vector<std::string_view>& parts, Script& sc);

    const std::map<std::pair<std::uint32_t, std::uint32_t>, bool>& types_;
    Summary& s_;
    const interp::KernelFn& kernel_;
    std::string error_;
    std::uint32_t entries_ = 0;
    std::map<std::uint32_t, std::uint32_t> outside_;  // CK_ID -> entry number (NoIndex: not built)
    std::vector<std::pair<pg::Guid, std::uint32_t>> protos_;
    std::uint32_t first_proto_ = 0;
    std::uint32_t stale_ = pg::NoIndex;
};

pg::Ref Builder::ref(std::string_view t) {
    std::uint32_t n = 0;
    if (t == "0")
        return {};
    if (t == "stale")
        return pg::Ref{stale_, 1};  // a freed number: a handle that resolves to nothing
    if (t.size() > 1 && t[0] == '#' && dec(t.substr(1), n) && n < entries_)
        return pg::Ref{n, 1};
    if (t.size() > 1 && t[0] == 'x' && dec(t.substr(1), n)) {
        const auto it = outside_.find(n);
        if (it == outside_.end()) {
            fail("reference to an object with no X line: " + std::string(t));
            return {};
        }
        ++s_.outside_refs;
        if (it->second == pg::NoIndex) {
            ++s_.outside_refs_unbuilt;
            return {};
        }
        return pg::Ref{it->second, 1};
    }
    fail("bad reference: " + std::string(t));
    return {};
}

template <pg::Kind K>
std::vector<pg::Id<K>> Builder::list(std::string_view t) {
    std::vector<pg::Id<K>> out;
    if (t == "-")
        return out;
    for (std::string_view r : split(t, ','))
        out.push_back(typed<K>(ref(r)));
    return out;
}

pg::PrototypeId Builder::proto(pg::Guid g, std::uint32_t ver) const {
    for (std::size_t i = 0; i < protos_.size(); ++i)
        if (protos_[i].first == g && protos_[i].second == ver)
            return pg::PrototypeId{first_proto_ + static_cast<std::uint32_t>(i), 1};
    return {};
}

// One structure line, restored as entry number n.
bool Builder::add(std::size_t n, const std::vector<std::string_view>& parts, Script& sc) {
    const std::string_view tag = parts[0];
    Fields f = fields(parts, 2);
    pg::Name nm;
    std::uint32_t id = 0;
    std::uint32_t oflags = 0;
    if (!name(f.get("name"), nm) || !dec(f.get("id"), id) || !hex(f.get("oflags"), oflags))
        return fail("bad common fields");
    pg::Ref got;
    if (tag == "B") {
        pg::Behavior b;
        b.name = nm;
        b.object_id = id;
        b.object_flags = oflags;
        const std::string_view kind = f.get("kind");
        // "none" (neither graph nor block data) walks like a function block: no graph part.
        b.kind = kind == "graph" ? pg::BehaviorKind::Graph : pg::BehaviorKind::Function;
        pg::Guid g;
        std::uint32_t ver = 0;
        if (!hex(f.get("flags"), b.flags) || !dec(f.get("prio"), b.priority) ||
            !dec(f.get("cclass"), b.compatible_class) || !dec(f.get("owner"), b.owner_object) ||
            !guid(f.get("proto"), g) || !hex(f.get("ver"), ver))
            return fail("bad behaviour fields");
        b.parent = typed<pg::Kind::Behavior>(ref(f.get("parent")));
        b.target = typed<pg::Kind::ParamIn>(ref(f.get("target")));
        const pg::PrototypeId pid = proto(g, ver);
        if (!(g == pg::Guid{}) || ver != 0) {
            b.prototype = pid;
            b.binding = pid;  // not in the trace; the scheduler does not read it
        }
        const std::string_view fn = f.get("fn");
        if (fn == "proto") {
            b.function.prototype = pid;
            sc.kernels.add(g, ver, kernel_);
        } else if (fn == "host") {
            b.function.host = HostReplay;
        } else if (kind == "function") {
            ++s_.fn_none_blocks;
        }
        const std::string_view cb = f.get("cb");
        if (cb == "proto")
            b.callback.prototype = pid;
        else if (cb == "host")
            b.callback.host = HostCallback;
        b.inputs = list<pg::Kind::Io>(f.get("in"));
        b.outputs = list<pg::Kind::Io>(f.get("out"));
        b.input_params = list<pg::Kind::ParamIn>(f.get("pin"));
        b.output_params = list<pg::Kind::Param>(f.get("pout"));
        b.local_params = list<pg::Kind::Param>(f.get("loc"));
        b.children = list<pg::Kind::Behavior>(f.get("subs"));
        b.links = list<pg::Kind::Link>(f.get("links"));
        b.operations = list<pg::Kind::Operation>(f.get("ops"));
        got = sc.m.restore(1, std::move(b));
    } else if (tag == "I") {
        pg::Io io;
        io.name = nm;
        io.object_id = id;
        io.object_flags = oflags;
        io.owner = typed<pg::Kind::Behavior>(ref(f.get("owner")));
        io.links = list<pg::Kind::Link>(f.get("links"));
        got = sc.m.restore(1, std::move(io));
    } else if (tag == "L") {
        pg::Link l;
        l.name = nm;
        l.object_id = id;
        l.object_flags = oflags;
        l.start = typed<pg::Kind::Io>(ref(f.get("start")));
        l.end = typed<pg::Kind::Io>(ref(f.get("end")));
        std::int32_t delay = 0;
        if (!dec(f.get("delay"), delay) || delay < -32768 || delay > 32767)
            return fail("bad link delay");
        l.initial_delay = static_cast<std::int16_t>(delay);
        if (delay != 0)
            ++s_.delayed_links;
        got = sc.m.restore(1, std::move(l));
    } else if (tag == "Pi") {
        pg::ParamIn p;
        p.name = nm;
        p.object_id = id;
        p.object_flags = oflags;
        if (!guid(f.get("type"), p.type))
            return fail("bad type");
        p.owner = ref(f.get("owner"));
        p.source = ref(f.get("source"));  // shared or direct by object_flags::ParamInShared, as in CK
        got = sc.m.restore(1, std::move(p));
    } else if (tag == "Po" || tag == "Pl") {
        pg::Param p;
        p.name = nm;
        p.object_id = id;
        p.object_flags = oflags;
        p.cls = tag == "Po" ? pg::ParamClass::Out : pg::ParamClass::Local;
        if (!guid(f.get("type"), p.type))
            return fail("bad type");
        p.owner = ref(f.get("owner"));
        if (tag == "Po")
            p.destinations = list<pg::Kind::Param>(f.get("dests"));
        got = sc.m.restore(1, std::move(p));
    } else if (tag == "O") {
        pg::Operation op;
        op.name = nm;
        op.object_id = id;
        op.object_flags = oflags;
        if (!guid(f.get("op"), op.operation))
            return fail("bad operation GUID");
        op.in1 = typed<pg::Kind::ParamIn>(ref(f.get("in1")));
        op.in2 = typed<pg::Kind::ParamIn>(ref(f.get("in2")));
        op.out = typed<pg::Kind::Param>(ref(f.get("out")));
        op.owner = typed<pg::Kind::Behavior>(ref(f.get("owner")));
        got = sc.m.restore(1, std::move(op));
    } else {
        return fail("unknown structure line " + std::string(tag));
    }
    if (!f.ok)
        return fail("missing field in a " + std::string(tag) + " line");
    if (got.index != n)
        return fail("entry numbering out of step");
    return error_.empty();
}

std::unique_ptr<Script> Builder::build(const std::vector<std::string>& text, std::string& error) {
    auto sc = std::make_unique<Script>();
    std::vector<std::vector<std::string_view>> entries;
    std::vector<std::vector<std::string_view>> outside;
    for (const std::string& line : text) {
        std::vector<std::string_view> parts = split(line, '\t');
        if (parts.size() < 2) {
            error = "short structure line";
            return nullptr;
        }
        (parts[0] == "X" ? outside : entries).push_back(std::move(parts));
    }
    entries_ = static_cast<std::uint32_t>(entries.size());

    // Numbers after the structure entries: X objects, prototypes, the stale slot.
    std::uint32_t next = entries_;
    for (const auto& parts : outside) {
        std::uint32_t id = 0;
        std::uint32_t cls = 0;
        Fields f = fields(parts, 2);
        if (parts[1].size() < 2 || !dec(parts[1].substr(1), id) || !dec(f.get("class"), cls)) {
            error = "bad X line";
            return nullptr;
        }
        outside_[id] = kind_of_class(cls) ? next++ : pg::NoIndex;
    }
    first_proto_ = next;
    bool any_stale = false;
    for (std::size_t n = 0; n < entries.size(); ++n) {
        const auto& parts = entries[n];
        std::uint32_t num = 0;
        if (parts[1].size() < 2 || parts[1][0] != '#' || !dec(parts[1].substr(1), num) || num != n) {
            error = "structure entries out of order";
            return nullptr;
        }
        if (parts[0] != "B")
            continue;
        Fields f = fields(parts, 2);
        pg::Guid g;
        std::uint32_t ver = 0;
        if (!guid(f.get("proto"), g) || !hex(f.get("ver"), ver)) {
            error = "bad prototype fields";
            return nullptr;
        }
        const bool named = !(g == pg::Guid{}) || ver != 0 || f.get("fn") == "proto" || f.get("cb") == "proto";
        if (named && !proto(g, ver))
            protos_.emplace_back(g, ver);
        any_stale = any_stale || f.get("target") == "stale";
    }
    if (any_stale)
        stale_ = first_proto_ + static_cast<std::uint32_t>(protos_.size());

    for (std::size_t n = 0; n < entries.size(); ++n) {
        if (!add(n, entries[n], *sc)) {
            error = "entry #" + std::to_string(n) + ": " + error_;
            return nullptr;
        }
    }
    for (const auto& parts : outside) {
        std::uint32_t id = 0;
        std::uint32_t cls = 0;
        pg::Name nm;
        Fields f = fields(parts, 2);
        dec(parts[1].substr(1), id);
        dec(f.get("class"), cls);
        if (!name(f.get("name"), nm)) {
            error = "bad X name";
            return nullptr;
        }
        const std::optional<pg::Kind> kind = kind_of_class(cls);
        if (!kind)
            continue;
        switch (*kind) {
        case pg::Kind::Behavior: sc->m.restore(1, floating<pg::Behavior>(nm, id)); break;
        case pg::Kind::Io: sc->m.restore(1, floating<pg::Io>(nm, id)); break;
        case pg::Kind::Link: sc->m.restore(1, floating<pg::Link>(nm, id)); break;
        case pg::Kind::ParamIn: sc->m.restore(1, floating<pg::ParamIn>(nm, id)); break;
        case pg::Kind::Param: {
            pg::Param p = floating<pg::Param>(nm, id);
            p.cls = cls == 3 ? pg::ParamClass::Out : pg::ParamClass::Local;
            sc->m.restore(1, std::move(p));
            break;
        }
        case pg::Kind::Operation: sc->m.restore(1, floating<pg::Operation>(nm, id)); break;
        case pg::Kind::Prototype: break;
        }
    }
    for (const auto& [g, ver] : protos_)
        sc->m.restore(1, pg::Prototype{g, ver});
    if (any_stale && !(sc->m.restore_free(2) && sc->m.set_free_order({stale_}))) {
        error = "cannot make the stale slot";
        return nullptr;
    }
    if (sc->m.entry_count() != (any_stale ? stale_ + 1 : first_proto_ + protos_.size())) {
        error = "entry numbering out of step";
        return nullptr;
    }
    if (entries.empty() || entries[0][0] != "B") {
        error = "entry #0 is not a behaviour";
        return nullptr;
    }
    sc->root = pg::BehaviorId{0, 1};
    sc->kernels.add_host(HostReplay, kernel_);

    // The walk must meet the entries in the order the block lists them
    // (CKDiagOracle's Collect numbers them as its walk meets them). An
    // operation is not a walk position (its three parameters are), so the O
    // lines are left out of the expected order.
    sc->items = state::walk(sc->m, sc->root);
    std::vector<std::uint32_t> expect;
    for (std::size_t n = 0; n < entries.size(); ++n)
        if (entries[n][0] != "O")
            expect.push_back(static_cast<std::uint32_t>(n));
    std::vector<std::uint32_t> met;
    std::vector<bool> seen(entries.size(), false);
    sc->flags_item.assign(sc->m.entry_count(), -1);
    sc->opaque.assign(sc->items.size(), false);
    for (std::size_t i = 0; i < sc->items.size(); ++i) {
        const state::ItemRef& it = sc->items[i];
        if (!sc->m.kind(it.entry) || it.entry.index >= entries_)
            continue;
        if (it.kind == state::ItemKind::BehaviorFlags && sc->flags_item[it.entry.index] < 0)
            sc->flags_item[it.entry.index] = static_cast<std::int32_t>(i);
        if (is_value_kind(static_cast<int>(it.kind))) {
            if (const pg::Param* p = sc->m.param(sc->m.as_param(it.entry))) {
                const auto t = types_.find({p->type.d1, p->type.d2});
                sc->opaque[i] = t != types_.end() && t->second;
            }
        }
        if (!seen[it.entry.index]) {
            seen[it.entry.index] = true;
            met.push_back(it.entry.index);
        }
    }
    if (met != expect) {
        std::size_t k = 0;
        while (k < met.size() && k < expect.size() && met[k] == expect[k])
            ++k;
        error = "the walk meets the entries in another order: at position " + std::to_string(k) + " it meets " +
                (k < met.size() ? "#" + std::to_string(met[k]) : std::string("nothing")) + ", the block lists " +
                (k < expect.size() ? "#" + std::to_string(expect[k]) : std::string("nothing"));
        return nullptr;
    }
    return sc;
}

// --- the replay ------------------------------------------------------------------

struct RootState {
    std::unique_ptr<Script> script;  // null until a structure block passed pass 0
    bool known = false;              // `expected` holds the state the records reconstruct
    bool synced = false;             // the store holds exactly `expected`
    bool finished = false;           // its final line was read
    bool dropped = false;
    std::vector<int> kinds;
    std::vector<Bytes> expected;
};

class Replayer {
public:
    Replayer(std::istream& in, Summary& s, std::size_t max_listed)
        : in_(in), s_(s), max_listed_(max_listed), kernel_([this](interp::BlockContext& ctx) { return on_call(ctx); }) {}

    void run();

private:
    bool next();
    void problem(const std::string& what);
    void difference(const std::string& what);
    bool read_mirror(std::vector<MirrorItem>& out);
    bool read_record(const std::vector<std::string_view>& head, Record& r);
    void process(Record& r);
    std::unique_ptr<Script> pass0(const Record& r);
    void replay(Record& r, RootState& rs);
    bool apply(std::vector<Bytes>& state, const std::vector<Change>& lines);
    bool load(Script& sc, std::size_t item, std::span<const std::uint8_t> file_value);
    Bytes as_file_value(const Script& sc, std::size_t item, const Bytes& value) const;
    std::int32_t limit_for(std::int64_t seq);
    std::int32_t on_call(interp::BlockContext& ctx);
    std::string where(const Record& r) const;

    std::istream& in_;
    Summary& s_;
    std::size_t max_listed_;
    interp::KernelFn kernel_;
    value::TypeRegistry no_types_;  // the replay kernels write raw state; no value rule runs

    std::string line_;
    std::uint64_t lineno_ = 0;
    std::map<std::pair<std::uint32_t, std::uint32_t>, bool> types_;  // GUID -> opaque
    std::map<int, RootState> roots_;
    std::vector<std::pair<std::int64_t, std::int32_t>> limits_;  // (max seq before the line, value)
    std::int64_t max_seq_ = 0;
    std::uint64_t gone_ = 0;
    bool ended_ = false;

    // The call being replayed.
    const Record* rec_ = nullptr;
    Script* script_ = nullptr;
    std::size_t cursor_ = 0;
    bool diverged_ = false;
    std::string divergence_;
};

bool Replayer::next() {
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
    if (head.size() < 4 || !dec(head[1], root) || !dec(head[2], r.number) || !dec(seq, r.seq) || !f.ok) {
        problem("bad exec line");
        return false;
    }
    r.root = static_cast<int>(root);
    r.in = std::string(f.get("in"));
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
// bytes, which as_file_value turns back into the same 8 bytes.
bool Replayer::load(Script& sc, std::size_t item, std::span<const std::uint8_t> file_value) {
    if (item >= sc.items.size())
        return false;
    if (sc.opaque[item] && !file_value.empty()) {
        if (file_value.size() != 8)
            return false;
        Bytes v(file_value.begin(), file_value.begin() + 4);
        v.resize(4 + u32_at(file_value, 4), 0);
        return state::load_item(sc.m, sc.store, sc.items[item], v);
    }
    return state::load_item(sc.m, sc.store, sc.items[item], file_value);
}

Bytes Replayer::as_file_value(const Script& sc, std::size_t item, const Bytes& value) const {
    if (!sc.opaque[item] || value.size() < 4)
        return value;
    Bytes v(value.begin(), value.begin() + 4);
    const auto size = static_cast<std::uint32_t>(value.size() - 4);
    for (int i = 0; i < 4; ++i)
        v.push_back(static_cast<std::uint8_t>(size >> (8 * i)));
    return v;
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

// The replay kernel: the block must be the one the record's next call names;
// it writes that call's c lines and returns its return value.
std::int32_t Replayer::on_call(interp::BlockContext& ctx) {
    if (diverged_ || !rec_ || !script_)
        return interp::block_result::Ok;
    const std::uint32_t num = ctx.block().index;
    const std::int32_t item = num < script_->flags_item.size() ? script_->flags_item[num] : -1;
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
    for (const Change& ch : c.changes) {
        if (!load(*script_, ch.item, ch.value)) {
            diverged_ = true;
            divergence_ = "call " + std::to_string(cursor_) + ": item " + std::to_string(ch.item) +
                          " cannot take the value of its c line";
            break;
        }
    }
    return c.ret;
}

std::unique_ptr<Script> Replayer::pass0(const Record& r) {
    std::string error;
    Builder builder(types_, s_, kernel_);
    std::unique_ptr<Script> sc = builder.build(r.struct_lines, error);
    const std::string head = "pass 0, root " + std::to_string(r.root) + " exec " + std::to_string(r.number) + ": ";
    if (!sc) {
        problem(head + error);
        return nullptr;
    }
    if (sc->items.size() != r.mirror.size()) {
        problem(head + "the walk has " + std::to_string(sc->items.size()) + " items, the mirror " +
                std::to_string(r.mirror.size()));
        return nullptr;
    }
    for (std::size_t i = 0; i < r.mirror.size(); ++i) {
        if (static_cast<int>(sc->items[i].kind) != r.mirror[i].kind) {
            problem(head + "item " + std::to_string(i) + " has kind " +
                    std::to_string(static_cast<int>(sc->items[i].kind)) + ", the mirror kind " +
                    std::to_string(r.mirror[i].kind));
            return nullptr;
        }
    }
    if (!sc->store.add_script(sc->m, sc->root)) {
        problem(head + "the store refuses the root");
        return nullptr;
    }
    for (std::size_t i = 0; i < r.mirror.size(); ++i) {
        if (!load(*sc, i, r.mirror[i].value)) {
            problem(head + "item " + std::to_string(i) + " cannot take its value " + hex_text(r.mirror[i].value));
            return nullptr;
        }
    }
    const std::optional<std::vector<state::Item>> got = state::mirror(sc->m, sc->store, sc->root);
    if (!got) {
        problem(head + "no mirror");
        return nullptr;
    }
    for (std::size_t i = 0; i < r.mirror.size(); ++i) {
        const Bytes v = as_file_value(*sc, i, (*got)[i].value);
        if (v != r.mirror[i].value) {
            problem(head + "item " + std::to_string(i) + " reads back as " + hex_text(v) + ", the file has " +
                    hex_text(r.mirror[i].value));
            return nullptr;
        }
    }
    ++s_.struct_ok;
    return sc;
}

void Replayer::replay(Record& r, RootState& rs) {
    Script& sc = *rs.script;
    ++s_.comparable;
    // The start state: the store follows `expected` record by record; after a
    // difference (or a record not replayed) it is loaded whole again.
    bool loaded = true;
    if (rs.synced) {
        for (const Change& ch : r.x)
            loaded = load(sc, ch.item, ch.value) && loaded;
    } else {
        for (std::size_t i = 0; i < rs.expected.size(); ++i)
            loaded = load(sc, i, rs.expected[i]) && loaded;
    }
    if (!loaded)
        problem(where(r) + ": the start state cannot be loaded");

    // The interpreter keeps the executed-behaviours list outside the store
    // (CKBehaviorManager::m_Behaviors). A fresh one per record: the list
    // starts empty and is dropped; CK's clearing of EXECUTEDLASTFRAME at the
    // next frame (PreProcess) reaches the replay as x lines, so begin_frame is
    // never called.
    interp::Interpreter interp(sc.m, sc.store, no_types_, sc.kernels);
    interp.set_max_iterations(limit_for(r.seq));
    rec_ = &r;
    script_ = &sc;
    cursor_ = 0;
    diverged_ = false;
    divergence_.clear();
    const std::int32_t ret = interp.execute(sc.root);
    rec_ = nullptr;
    script_ = nullptr;

    bool differs = false;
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
    const std::optional<std::vector<state::Item>> got = state::mirror(sc.m, sc.store, sc.root);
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
        const Bytes have = as_file_value(sc, i, (*got)[i].value);
        if (have == want)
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

void Replayer::process(Record& r) {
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

    if (r.has_struct) {
        ++(r.rewrite ? s_.struct_rewrite : s_.struct_first);
        rs.script = pass0(r);
        rs.kinds.clear();
        rs.expected.clear();
        for (MirrorItem& item : r.mirror) {
            rs.kinds.push_back(item.kind);
            rs.expected.push_back(std::move(item.value));
        }
        rs.known = true;
        rs.synced = rs.script != nullptr;  // pass 0 loaded exactly this mirror
    } else if (!rs.known) {
        if (!r.broken)
            problem(where(r) + ": changes without a known start state");
        return;
    } else if (!apply(rs.expected, r.x)) {
        rs.known = false;
        rs.synced = false;
        return;
    }
    if (comparable && !rs.script)
        not_comparable(s_.nc_no_program);

    if (comparable) {
        replay(r, rs);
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
    int tail_root = -1;
    while (next()) {
        if (line_.empty())
            continue;
        const std::vector<std::string_view> parts = split(line_, '\t');
        const std::string_view tag = parts[0];
        if (tag != "x")
            tail_root = -1;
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
            types_[{g.d1, g.d2}] = f.get("opaque") == "1";
        } else if (tag == "root") {
            std::int32_t n = 0;
            if (parts.size() < 2 || !dec(parts[1], n) || roots_.count(n)) {
                problem("bad or repeated root line");
                continue;
            }
            roots_[n];
            ++s_.roots;
        } else if (tag == "exec") {
            Record r;
            if (!read_record(parts, r))
                return;
            process(r);
        } else if (tag == "drop") {
            std::int32_t n = 0;
            ++s_.drops;
            if (parts.size() >= 2 && dec(parts[1], n) && roots_.count(n))
                roots_[n].dropped = true;
            else
                problem("bad drop line");
        } else if (tag == "untraced") {
            ++s_.untraced;
        } else if (tag == "tail") {
            std::int32_t n = 0;
            if (parts.size() != 2 || !dec(parts[1], n) || !roots_.count(n))
                problem("bad tail line");
            else
                tail_root = n;
        } else if (tag == "x") {
            Change ch;
            if (tail_root < 0 || parts.size() != 3 || !dec(parts[1], ch.item) || !bytes(parts[2], ch.value)) {
                problem("an x line outside a record or tail");
                continue;
            }
            RootState& rs = roots_[tail_root];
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
            if (parts[2] == "none") {
                ++s_.finals_none;
                continue;
            }
            std::vector<MirrorItem> closing;
            if (!next() || !read_mirror(closing))
                return;
            ++s_.finals;
            if (!rs.known) {
                problem("pass 1, root " + std::to_string(n) + ": no known state to compare with its closing mirror");
                continue;
            }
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
        } else if (tag == "endtrace") {
            ended_ = true;
        } else {
            problem("unknown line: " + std::string(tag));
        }
    }
    if (!ended_)
        problem("no endtrace line: the file is not complete");
}

}  // namespace

Summary replay(std::istream& in, std::size_t max_listed) {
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
    Replayer(in, s, max_listed).run();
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
    line("not compared: break %llu, edited %llu, end - %llu, after final %llu, call -1 %llu, nested in= %llu, "
         "no program %llu; drop %llu, untraced %llu",
         ull(s.nc_break), ull(s.nc_edited), ull(s.nc_end_dash), ull(s.nc_after_final), ull(s.nc_call_outside),
         ull(s.nc_nested), ull(s.nc_no_program), ull(s.drops), ull(s.untraced));
    line("data: %llu delayed links in structures; %llu replayed records end with a delayed link in flight, %llu with "
         "a non-empty iterator stack",
         ull(s.delayed_links), ull(s.records_delayed_list), ull(s.records_stack_left));
    line("data: %llu block returns other than 0/1, %llu Execute returns other than 0, %llu function blocks without "
         "a function, %llu references outside the walk (%llu to a class built as NULL)",
         ull(s.calls_other_ret), ull(s.end_nonzero), ull(s.fn_none_blocks), ull(s.outside_refs),
         ull(s.outside_refs_unbuilt));
    for (const std::string& p : s.problems)
        out += "problem: " + p + '\n';
    if (s.problem_count > s.problems.size())
        line("problem: ... %llu more", ull(s.problem_count - s.problems.size()));
    for (const std::string& d : s.differences)
        out += "difference: " + d + '\n';
    if (s.diff_records > s.differences.size())
        line("difference: ... (%llu records differ)", ull(s.diff_records));
    out += s.problem_count ? "RESULT: PROBLEMS\n" : s.diff_records ? "RESULT: DIFFERENCES\n" : "RESULT: ZERO-DIFFERENCES\n";
    return out;
}

}  // namespace reck2::oracle
