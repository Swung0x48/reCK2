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
#include "reck2/program/flags.hpp"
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
    std::uint32_t tick = 0;  // CK's main tick count when it started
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

// --- the VM: every root in one module and one store ------------------------------

// One VM per trace (n1-handles.md H1): the entries of every root in one
// module, their state in one store, one interpreter whose executed-behaviours
// list lives as long as the trace. A CK object is one entry, found by its
// CK_ID in the object table, as the handle layer will find it (H3).
struct Vm {
    Vm() = default;
    Vm(const Vm&) = delete;  // the interpreter holds references to the members
    Vm& operator=(const Vm&) = delete;

    pg::Module m;
    state::Store store;
    value::TypeRegistry no_types;  // the replay kernels write raw state; no value rule runs
    interp::KernelRegistry kernels;
    interp::Interpreter interp{m, store, no_types, kernels};
    std::map<std::uint32_t, pg::Ref> objects;  // CK_ID -> entry
    pg::Ref stale;                             // a freed number, made on first use
};

// How many live roots hold a CK_ID: as an entry of their walk, or as an
// object outside their walk that they reference (an X line). An entry no
// live root holds is freed: its object is gone in CK (a destroyed root takes
// its entries with it, and CK hands their CK_IDs out again).
struct Holding {
    std::uint32_t walk = 0;
    std::uint32_t refs = 0;
};

struct RootState {
    bool installed = false;  // its last structure block passed pass 0: root, items, ... are valid
    pg::BehaviorId root;
    std::vector<state::ItemRef> items;     // walk(m, root)
    std::vector<bool> opaque;              // per item: an opaque parameter type (oracle-trace.md 4.1)
    std::vector<std::int32_t> flags_item;  // per entry number: its BehaviorFlags item, -1 for none
    std::vector<std::uint32_t> walk_ids;   // CK_IDs it holds, from its last structure block
    std::vector<std::uint32_t> ref_ids;

    bool known = false;     // `expected` holds the state the records reconstruct
    bool synced = false;    // the store holds exactly `expected` (frame start aside)
    bool finished = false;  // its final line was read
    bool dropped = false;
    std::vector<int> kinds;
    std::vector<Bytes> expected;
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

// The entry kind of a structure line's tag.
std::optional<pg::Kind> kind_of_tag(std::string_view tag) {
    if (tag == "B") return pg::Kind::Behavior;
    if (tag == "I") return pg::Kind::Io;
    if (tag == "L") return pg::Kind::Link;
    if (tag == "Pi") return pg::Kind::ParamIn;
    if (tag == "Po" || tag == "Pl") return pg::Kind::Param;
    if (tag == "O") return pg::Kind::Operation;
    return std::nullopt;
}

// A new entry of `kind` with nothing in it yet; the caller writes it whole.
pg::Ref new_entry(pg::Module& m, pg::Kind kind) {
    switch (kind) {
    case pg::Kind::Behavior: return m.new_behavior({});
    case pg::Kind::Io: return m.new_io({});
    case pg::Kind::Link: return m.new_link();
    case pg::Kind::ParamIn: return m.new_param_in({}, {});
    case pg::Kind::Param: return m.new_param(pg::ParamClass::Local, {}, {});
    case pg::Kind::Operation: return m.new_operation({});
    case pg::Kind::Prototype: break;
    }
    return {};
}

template <pg::Kind K>
pg::Id<K> typed(pg::Ref r) {
    return pg::Id<K>{r.index, r.generation};
}

// A new entry of `kind` that has only a name and a CK_ID: an object outside
// the walk, of which nothing else is known. A parameter of class 3 is an
// output parameter, any other a local.
pg::Ref new_named_entry(pg::Module& m, pg::Kind kind, std::uint32_t cls, const pg::Name& nm, std::uint32_t id) {
    const pg::Ref e = new_entry(m, kind);
    const auto name_it = [&nm, id](auto* entry) {
        *entry = {};  // nothing of what new_entry put in is known
        entry->name = nm;
        entry->object_id = id;
    };
    switch (kind) {
    case pg::Kind::Behavior: name_it(m.behavior_mut(typed<pg::Kind::Behavior>(e))); break;
    case pg::Kind::Io: name_it(m.io_mut(typed<pg::Kind::Io>(e))); break;
    case pg::Kind::Link: name_it(m.link_mut(typed<pg::Kind::Link>(e))); break;
    case pg::Kind::ParamIn: name_it(m.param_in_mut(typed<pg::Kind::ParamIn>(e))); break;
    case pg::Kind::Param:
        name_it(m.param_mut(typed<pg::Kind::Param>(e)));
        m.param_mut(typed<pg::Kind::Param>(e))->cls = cls == 3 ? pg::ParamClass::Out : pg::ParamClass::Local;
        break;
    case pg::Kind::Operation: name_it(m.operation_mut(typed<pg::Kind::Operation>(e))); break;
    case pg::Kind::Prototype: break;
    }
    return e;
}

// What one structure block did to the VM.
struct Installed {
    pg::BehaviorId root;
    std::vector<std::uint32_t> walk_ids;      // CK_ID per structure entry #n
    std::vector<pg::Ref> entries;             // entry per structure entry #n
    std::vector<std::uint32_t> ref_ids;       // X objects that have an entry
    bool touched_others = false;              // it rewrote an entry another live root's walk holds
};

// Writes one structure block (oracle-trace.md 4.3) into the VM's module.
// Structure entry #n is the entry of its CK_ID: the existing one when the
// object table has it (the same CK object, in this root's walk before or in
// another root's, or an X object some root references), else a new one. Its
// program fields are written whole from the line, so every list goes in
// exactly as CK held it; no edit operation runs and nothing is re-sorted. An
// X object the table does not have becomes a floating entry of its class's
// kind (no state; a class no kind stands for is a NULL reference).
class StructureWriter {
public:
    StructureWriter(Vm& vm, Summary& s, const interp::KernelFn& kernel,
                    const std::map<std::uint32_t, Holding>& holding, const RootState& rs)
        : vm_(vm), s_(s), kernel_(kernel), holding_(holding), rs_(rs) {}

    bool write(const std::vector<std::string>& text, Installed& out, std::string& error);

private:
    bool fail(std::string why) {
        if (error_.empty())
            error_ = std::move(why);
        return false;
    }
    // Holders of a CK_ID other than this root's previous structure block.
    Holding others(std::uint32_t id) const;
    pg::Ref ref(std::string_view t);
    template <pg::Kind K>
    std::vector<pg::Id<K>> list(std::string_view t);
    bool fill(std::size_t n, const std::vector<std::string_view>& parts);

    Vm& vm_;
    Summary& s_;
    const interp::KernelFn& kernel_;
    const std::map<std::uint32_t, Holding>& holding_;
    const RootState& rs_;
    std::string error_;
    std::vector<pg::Ref> entry_;                   // per structure entry #n
    std::map<std::uint32_t, bool> declared_;       // X CK_IDs of this block -> built as an entry
};

Holding StructureWriter::others(std::uint32_t id) const {
    Holding h;
    if (const auto it = holding_.find(id); it != holding_.end())
        h = it->second;
    if (std::find(rs_.walk_ids.begin(), rs_.walk_ids.end(), id) != rs_.walk_ids.end())
        --h.walk;
    if (std::find(rs_.ref_ids.begin(), rs_.ref_ids.end(), id) != rs_.ref_ids.end())
        --h.refs;
    return h;
}

pg::Ref StructureWriter::ref(std::string_view t) {
    std::uint32_t n = 0;
    if (t == "0")
        return {};
    if (t == "stale") {
        if (!vm_.stale) {
            // Any freed number is a handle that resolves to nothing.
            const pg::Ref r = vm_.m.new_param_in({}, {});
            vm_.m.free_entry(r);
            vm_.stale = r;
        }
        return vm_.stale;
    }
    if (t.size() > 1 && t[0] == '#' && dec(t.substr(1), n) && n < entry_.size())
        return entry_[n];
    if (t.size() > 1 && t[0] == 'x' && dec(t.substr(1), n)) {
        const auto it = declared_.find(n);
        if (it == declared_.end()) {
            fail("reference to an object with no X line: " + std::string(t));
            return {};
        }
        ++s_.outside_refs;
        if (!it->second) {
            ++s_.outside_refs_unbuilt;
            return {};
        }
        return vm_.objects.at(n);
    }
    fail("bad reference: " + std::string(t));
    return {};
}

template <pg::Kind K>
std::vector<pg::Id<K>> StructureWriter::list(std::string_view t) {
    std::vector<pg::Id<K>> out;
    if (t == "-")
        return out;
    for (std::string_view r : split(t, ','))
        out.push_back(typed<K>(ref(r)));
    return out;
}

// Writes structure entry #n from its line.
bool StructureWriter::fill(std::size_t n, const std::vector<std::string_view>& parts) {
    pg::Module& m = vm_.m;
    const std::string_view tag = parts[0];
    const pg::Ref self = entry_[n];
    Fields f = fields(parts, 2);
    pg::Name nm;
    std::uint32_t id = 0;
    std::uint32_t oflags = 0;
    if (!name(f.get("name"), nm) || !dec(f.get("id"), id) || !hex(f.get("oflags"), oflags))
        return fail("bad common fields");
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
        const std::string_view fn = f.get("fn");
        const std::string_view cb = f.get("cb");
        const bool reported = !(g == pg::Guid{}) || ver != 0;
        const pg::PrototypeId pid = reported || fn == "proto" || cb == "proto" ? m.add_prototype(g, ver)
                                                                              : pg::PrototypeId{};
        if (reported) {
            b.prototype = pid;
            b.binding = pid;  // not in the trace; the scheduler does not read it
        }
        if (fn == "proto") {
            b.function.prototype = pid;
            vm_.kernels.add(g, ver, kernel_);
        } else if (fn == "host") {
            b.function.host = HostReplay;
        } else if (kind == "function") {
            ++s_.fn_none_blocks;
        }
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
        *m.behavior_mut(typed<pg::Kind::Behavior>(self)) = std::move(b);
    } else if (tag == "I") {
        pg::Io io;
        io.name = nm;
        io.object_id = id;
        io.object_flags = oflags;
        io.owner = typed<pg::Kind::Behavior>(ref(f.get("owner")));
        io.links = list<pg::Kind::Link>(f.get("links"));
        *m.io_mut(typed<pg::Kind::Io>(self)) = std::move(io);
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
        *m.link_mut(typed<pg::Kind::Link>(self)) = std::move(l);
    } else if (tag == "Pi") {
        pg::ParamIn p;
        p.name = nm;
        p.object_id = id;
        p.object_flags = oflags;
        if (!guid(f.get("type"), p.type))
            return fail("bad type");
        p.owner = ref(f.get("owner"));
        p.source = ref(f.get("source"));  // shared or direct by object_flags::ParamInShared, as in CK
        *m.param_in_mut(typed<pg::Kind::ParamIn>(self)) = std::move(p);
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
        *m.param_mut(typed<pg::Kind::Param>(self)) = std::move(p);
    } else {  // "O"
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
        *m.operation_mut(typed<pg::Kind::Operation>(self)) = std::move(op);
    }
    if (!f.ok)
        return fail("missing field in a " + std::string(tag) + " line");
    return error_.empty();
}

bool StructureWriter::write(const std::vector<std::string>& text, Installed& out, std::string& error) {
    // The lines are read and the CK_IDs checked before the module changes. A
    // line that fill() refuses later (a missing field, a bad value) leaves the
    // module half written and the new entries held by no root; the root is
    // then not installed.
    std::vector<std::vector<std::string_view>> entries;
    std::vector<std::vector<std::string_view>> outside;
    std::vector<pg::Kind> kinds;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> xs;  // (CK_ID, class)
    for (const std::string& line : text) {
        std::vector<std::string_view> parts = split(line, '\t');
        if (parts.size() < 2) {
            error = "short structure line";
            return false;
        }
        if (parts[0] == "X") {
            std::uint32_t id = 0;
            std::uint32_t cls = 0;
            Fields f = fields(parts, 2);
            pg::Name nm;
            if (parts[1].size() < 2 || !dec(parts[1].substr(1), id) || !dec(f.get("class"), cls) ||
                !name(f.get("name"), nm)) {
                error = "bad X line";
                return false;
            }
            xs.emplace_back(id, cls);
            outside.push_back(std::move(parts));
            continue;
        }
        std::uint32_t num = 0;
        std::uint32_t id = 0;
        const std::optional<pg::Kind> kind = kind_of_tag(parts[0]);
        Fields f = fields(parts, 2);
        if (!kind) {
            error = "unknown structure line " + std::string(parts[0]);
            return false;
        }
        if (parts[1].size() < 2 || parts[1][0] != '#' || !dec(parts[1].substr(1), num) || num != entries.size() ||
            !dec(f.get("id"), id)) {
            error = "structure entries out of order, or without a CK_ID";
            return false;
        }
        kinds.push_back(*kind);
        out.walk_ids.push_back(id);
        entries.push_back(std::move(parts));
    }
    if (entries.empty() || kinds[0] != pg::Kind::Behavior) {
        error = "entry #0 is not a behaviour";
        return false;
    }
    // A CK_ID whose entry has another kind: CK destroyed the object and gave
    // its CK_ID to a new one. Only this root's previous block may still hold
    // the old entry; it goes, and the CK_ID gets a new entry below.
    std::vector<std::uint32_t> replaced;
    const auto other_kind = [this, &replaced](std::uint32_t id, std::optional<pg::Kind> kind) {
        const auto it = vm_.objects.find(id);
        if (it == vm_.objects.end() || !kind || vm_.m.kind(it->second) == kind)
            return false;
        const Holding h = others(id);
        if (h.walk > 0 || h.refs > 0)
            return true;
        replaced.push_back(id);
        return false;
    };
    for (std::size_t n = 0; n < entries.size(); ++n) {
        if (std::find(out.walk_ids.begin(), out.walk_ids.begin() + static_cast<std::ptrdiff_t>(n), out.walk_ids[n]) !=
            out.walk_ids.begin() + static_cast<std::ptrdiff_t>(n)) {
            error = "entry #" + std::to_string(n) + ": its CK_ID is listed twice";
            return false;
        }
        if (other_kind(out.walk_ids[n], kinds[n])) {
            error = "entry #" + std::to_string(n) + ": its CK_ID is another root's entry of another kind";
            return false;
        }
    }
    for (const auto& [id, cls] : xs) {
        if (other_kind(id, kind_of_class(cls))) {
            error = "X object " + std::to_string(id) + " is another root's entry of another kind";
            return false;
        }
    }
    for (std::uint32_t id : replaced) {
        const auto it = vm_.objects.find(id);
        if (it == vm_.objects.end())
            continue;  // listed twice
        vm_.m.free_entry(it->second);
        vm_.objects.erase(it);
        ++s_.entries_freed;
    }

    // The entries: existing by CK_ID, or new.
    for (std::size_t n = 0; n < entries.size(); ++n) {
        const std::uint32_t id = out.walk_ids[n];
        const auto it = vm_.objects.find(id);
        if (it == vm_.objects.end()) {
            entry_.push_back(new_entry(vm_.m, kinds[n]));
            vm_.objects[id] = entry_.back();
            continue;
        }
        entry_.push_back(it->second);
        const Holding h = others(id);
        if (h.walk > 0) {
            ++s_.shared_entries;
            out.touched_others = true;
        } else if (h.refs > 0) {
            ++s_.floating_adopted;
        }
    }
    for (std::size_t k = 0; k < xs.size(); ++k) {
        const auto [id, cls] = xs[k];
        const std::optional<pg::Kind> kind = kind_of_class(cls);
        const auto it = vm_.objects.find(id);
        if (it != vm_.objects.end()) {
            // The object is someone's entry already (when the class has no kind,
            // the reference stays NULL, as before).
            declared_[id] = kind.has_value();
            if (kind) {
                out.ref_ids.push_back(id);
                if (std::find(out.walk_ids.begin(), out.walk_ids.end(), id) == out.walk_ids.end() &&
                    others(id).walk > 0)
                    ++s_.cross_root_refs;
            }
            continue;
        }
        declared_[id] = kind.has_value();
        if (!kind)
            continue;
        pg::Name nm;
        name(fields(outside[k], 2).get("name"), nm);
        const pg::Ref e = new_named_entry(vm_.m, *kind, cls, nm, id);
        vm_.objects[id] = e;
        out.ref_ids.push_back(id);
    }

    for (std::size_t n = 0; n < entries.size(); ++n) {
        if (!fill(n, entries[n])) {
            error = "entry #" + std::to_string(n) + ": " + error_;
            return false;
        }
    }
    out.entries = entry_;
    out.root = typed<pg::Kind::Behavior>(entry_[0]);
    return true;
}

// --- pass 0: reading the references back -----------------------------------------

// The CK_ID of the entry a handle names; nullopt when it names none.
std::optional<std::uint32_t> object_id_of(const pg::Module& m, pg::Ref r) {
    const std::optional<pg::Kind> k = m.kind(r);
    if (!k)
        return std::nullopt;
    switch (*k) {
    case pg::Kind::Behavior: return m.behavior(m.as_behavior(r))->object_id;
    case pg::Kind::Io: return m.io(m.as_io(r))->object_id;
    case pg::Kind::Link: return m.link(m.as_link(r))->object_id;
    case pg::Kind::ParamIn: return m.param_in(m.as_param_in(r))->object_id;
    case pg::Kind::Param: return m.param(m.as_param(r))->object_id;
    case pg::Kind::Operation: return m.operation(m.as_operation(r))->object_id;
    case pg::Kind::Prototype: break;
    }
    return std::nullopt;
}

template <pg::Kind K>
std::vector<pg::Ref> refs_of(const std::vector<pg::Id<K>>& ids) {
    return std::vector<pg::Ref>(ids.begin(), ids.end());
}

// One reference field of a structure line as the module holds it: its key,
// the kind its entries must have (nullopt: any) and the handles.
struct RefField {
    std::string_view key;
    std::optional<pg::Kind> kind;
    std::vector<pg::Ref> got;
};

// The reference fields of an entry of the kind `tag` stands for, read
// through the module's read access (oracle-trace.md 4.3).
std::vector<RefField> ref_fields(const pg::Module& m, std::string_view tag, pg::Ref e) {
    using K = pg::Kind;
    if (tag == "B") {
        const pg::Behavior& b = *m.behavior(m.as_behavior(e));
        return {{"parent", K::Behavior, {b.parent}},        {"target", K::ParamIn, {b.target}},
                {"in", K::Io, refs_of(b.inputs)},           {"out", K::Io, refs_of(b.outputs)},
                {"pin", K::ParamIn, refs_of(b.input_params)}, {"pout", K::Param, refs_of(b.output_params)},
                {"loc", K::Param, refs_of(b.local_params)}, {"subs", K::Behavior, refs_of(b.children)},
                {"links", K::Link, refs_of(b.links)},       {"ops", K::Operation, refs_of(b.operations)}};
    }
    if (tag == "I") {
        const pg::Io& io = *m.io(m.as_io(e));
        return {{"owner", K::Behavior, {io.owner}}, {"links", K::Link, refs_of(io.links)}};
    }
    if (tag == "L") {
        const pg::Link& l = *m.link(m.as_link(e));
        return {{"start", K::Io, {l.start}}, {"end", K::Io, {l.end}}};
    }
    if (tag == "Pi") {
        const pg::ParamIn& p = *m.param_in(m.as_param_in(e));
        return {{"owner", std::nullopt, {p.owner}}, {"source", std::nullopt, {p.source}}};
    }
    if (tag == "Po" || tag == "Pl") {
        const pg::Param& p = *m.param(m.as_param(e));
        std::vector<RefField> out{{"owner", std::nullopt, {p.owner}}};
        if (tag == "Po")
            out.push_back({"dests", K::Param, refs_of(p.destinations)});
        return out;
    }
    const pg::Operation& op = *m.operation(m.as_operation(e));  // "O"
    return {{"in1", K::ParamIn, {op.in1}}, {"in2", K::ParamIn, {op.in2}},
            {"out", K::Param, {op.out}},   {"owner", K::Behavior, {op.owner}}};
}

// Reads back what a structure block put into the module, apart from the
// writer: structure entry #n must be an entry of its line's kind with its
// line's CK_ID, and every reference field must name the entry of the CK_ID
// the line names (#n: the CK_ID of line n; x<id>: id), of the field's kind,
// and that entry must be the object table's entry of the CK_ID (`objects`),
// not a second entry carrying the same CK_ID. 0 must be empty, stale a handle
// that names nothing, and a reference to an X object whose class no entry
// kind stands for empty. Returns the number of references checked; nullopt
// with `error` set at the first mismatch.
std::optional<std::uint64_t> read_back(const pg::Module& m, const std::map<std::uint32_t, pg::Ref>& objects,
                                       const std::vector<std::string>& text, const std::vector<pg::Ref>& entries,
                                       std::string& error) {
    std::vector<std::vector<std::string_view>> lines;
    std::vector<std::uint32_t> ids;            // CK_ID per structure entry #n
    std::map<std::uint32_t, std::uint32_t> classes;  // X CK_ID -> class
    for (const std::string& line : text) {
        std::vector<std::string_view> parts = split(line, '\t');
        std::uint32_t id = 0;
        std::uint32_t cls = 0;
        if (parts[0] == "X") {
            if (dec(parts[1].substr(1), id) && dec(fields(parts, 2).get("class"), cls))
                classes[id] = cls;
            continue;
        }
        dec(fields(parts, 2).get("id"), id);
        ids.push_back(id);
        lines.push_back(std::move(parts));
    }
    const auto names = [&](std::string_view t, std::optional<pg::Kind> kind, pg::Ref h) {
        std::uint32_t n = 0;
        if (t == "0")
            return !h;
        if (t == "stale")
            return h && !m.kind(h);
        std::optional<std::uint32_t> want;
        if (t.size() > 1 && t[0] == '#' && dec(t.substr(1), n) && n < ids.size()) {
            want = ids[n];
        } else if (t.size() > 1 && t[0] == 'x' && dec(t.substr(1), n) && classes.count(n)) {
            if (!kind_of_class(classes[n]))
                return !h;
            want = n;
        } else {
            return false;
        }
        const auto it = objects.find(*want);
        return it != objects.end() && it->second == h && object_id_of(m, h) == want && (!kind || m.kind(h) == kind);
    };
    std::uint64_t checked = 0;
    for (std::size_t n = 0; n < lines.size(); ++n) {
        const std::string head = "read-back, entry #" + std::to_string(n) + ": ";
        const auto it = objects.find(ids[n]);
        if (n >= entries.size() || m.kind(entries[n]) != kind_of_tag(lines[n][0]) ||
            object_id_of(m, entries[n]) != ids[n] || it == objects.end() || !(it->second == entries[n])) {
            error = head + "it is not the table's entry of its line's CK_ID with its line's kind";
            return std::nullopt;
        }
        Fields f = fields(lines[n], 2);
        for (const RefField& field : ref_fields(m, lines[n][0], entries[n])) {
            const std::string_view value = f.get(field.key);
            const std::vector<std::string_view> tokens =
                value == "-" ? std::vector<std::string_view>{} : split(value, ',');
            bool ok = f.ok && tokens.size() == field.got.size();
            for (std::size_t k = 0; ok && k < tokens.size(); ++k)
                ok = names(tokens[k], field.kind, field.got[k]);
            if (!ok) {
                error = head + std::string(field.key) + "= does not read back as the line names it";
                return std::nullopt;
            }
            checked += tokens.size();
        }
    }
    return checked;
}

// One CK object is one entry: every live entry but a prototype must be the
// object table's entry of its own CK_ID. A second entry carrying a CK_ID
// (one the writer made instead of reusing the table's, or an older one a
// referrer kept) breaks it even when every handle still reads back the right
// CK_ID. Counts the entries checked into `checked`; returns the first
// violation, empty when there is none.
std::string object_table_violation(const pg::Module& m, const std::map<std::uint32_t, pg::Ref>& objects,
                                   std::uint64_t& checked) {
    for (std::uint32_t i = 0; i < m.entry_count(); ++i) {
        const pg::Ref e = m.entry(i);
        if (!e || m.kind(e) == pg::Kind::Prototype)
            continue;
        ++checked;
        const std::optional<std::uint32_t> id = object_id_of(m, e);
        const auto it = id ? objects.find(*id) : objects.end();
        if (it == objects.end() || !(it->second == e))
            return "entry " + std::to_string(i) + " is not the object table's entry of its CK_ID";
    }
    return {};
}

// --- the replay ------------------------------------------------------------------

class Replayer {
public:
    Replayer(std::istream& in, Summary& s, std::size_t max_listed)
        : in_(in), s_(s), max_listed_(max_listed), kernel_([this](interp::BlockContext& ctx) { return on_call(ctx); }) {
        vm_.kernels.add_host(HostReplay, kernel_);
    }

    void run();

private:
    bool next();
    void problem(const std::string& what);
    void difference(const std::string& what);
    bool read_mirror(std::vector<MirrorItem>& out);
    bool read_record(const std::vector<std::string_view>& head, Record& r);
    void process(Record& r);
    void frame_start(const Record& r);
    bool install(const Record& r, int num, RootState& rs);
    void hold(const std::vector<std::uint32_t>& walk, const std::vector<std::uint32_t>& refs, int delta);
    void release(RootState& rs);
    void check_start(const Record& r, RootState& rs, const std::map<std::uint32_t, Bytes>& before_x);
    void replay(Record& r, RootState& rs, const std::map<std::uint32_t, Bytes>& before_x);
    bool apply(std::vector<Bytes>& state, const std::vector<Change>& lines);
    bool load(const RootState& rs, std::size_t item, std::span<const std::uint8_t> file_value);
    Bytes as_file_value(const RootState& rs, std::size_t item, const Bytes& value) const;
    std::int32_t limit_for(std::int64_t seq);
    std::int32_t on_call(interp::BlockContext& ctx);
    std::string where(const Record& r) const;

    std::istream& in_;
    Summary& s_;
    std::size_t max_listed_;
    interp::KernelFn kernel_;
    Vm vm_;
    std::map<std::uint32_t, Holding> holding_;  // CK_ID -> live roots holding it

    std::string line_;
    std::uint64_t lineno_ = 0;
    std::map<std::pair<std::uint32_t, std::uint32_t>, bool> types_;  // GUID -> opaque
    std::map<int, RootState> roots_;
    std::vector<std::pair<std::int64_t, std::int32_t>> limits_;  // (max seq before the line, value)
    std::int64_t max_seq_ = 0;
    std::int64_t tick_ = -1;  // tick of the last record
    std::uint64_t gone_ = 0;
    bool ended_ = false;

    // The call being replayed.
    const Record* rec_ = nullptr;
    const RootState* root_ = nullptr;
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
    const std::string_view tick = f.get("tick");
    if (head.size() < 4 || !dec(head[1], root) || !dec(head[2], r.number) || !dec(seq, r.seq) ||
        !dec(tick, r.tick) || !f.ok) {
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
bool Replayer::load(const RootState& rs, std::size_t item, std::span<const std::uint8_t> file_value) {
    if (item >= rs.items.size())
        return false;
    if (rs.opaque[item] && !file_value.empty()) {
        if (file_value.size() != 8)
            return false;
        Bytes v(file_value.begin(), file_value.begin() + 4);
        v.resize(4 + u32_at(file_value, 4), 0);
        return state::load_item(vm_.m, vm_.store, rs.items[item], v);
    }
    return state::load_item(vm_.m, vm_.store, rs.items[item], file_value);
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
                vm_.m.free_entry(it->second);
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
// of its objects.
void Replayer::release(RootState& rs) {
    hold(rs.walk_ids, rs.ref_ids, -1);
    rs.walk_ids.clear();
    rs.ref_ids.clear();
    rs.installed = false;
    rs.synced = false;
    ++s_.releases;
}

// Installs one structure block of root `num` into the VM and checks it (pass
// 0). A first block of a new root adds its entries and its store block. A
// block for a root whose root entry already has a store block (a rewrite)
// rebuilds the store: CK's state is kept by position, through every other
// root's mirror, so the entries can take new numbers.
bool Replayer::install(const Record& r, int num, RootState& rs) {
    const std::string head = "pass 0, root " + std::to_string(r.root) + " exec " + std::to_string(r.number) + ": ";
    rs.installed = false;

    // A rewrite: the root's entry (its CK_ID is on the first line) has state
    // already. Then the other roots' state is kept by position.
    bool rebuild = false;
    for (const std::string& line : r.struct_lines) {
        const std::vector<std::string_view> parts = split(line, '\t');
        if (parts[0] == "X")
            continue;
        std::uint32_t id = 0;
        const auto it = dec(fields(parts, 2).get("id"), id) ? vm_.objects.find(id) : vm_.objects.end();
        rebuild = it != vm_.objects.end() && vm_.store.script(vm_.m.as_behavior(it->second)) != nullptr;
        break;
    }
    std::map<int, std::vector<state::Item>> kept;
    for (const auto& [n, other] : roots_) {
        if (!rebuild || n == num || !other.installed)
            continue;
        std::optional<std::vector<state::Item>> mir = state::mirror(vm_.m, vm_.store, other.root);
        if (!mir) {
            problem(head + "root " + std::to_string(n) + " has no mirror before the install");
            return false;
        }
        kept[n] = std::move(*mir);
    }

    Installed got;
    std::string error;
    StructureWriter writer(vm_, s_, kernel_, holding_, rs);
    const bool written = writer.write(r.struct_lines, got, error);
    if (written) {
        // The new block holds its objects before the old one lets go, so the
        // objects in both keep their entries.
        hold(got.walk_ids, got.ref_ids, +1);
        hold(rs.walk_ids, rs.ref_ids, -1);
        rs.walk_ids = got.walk_ids;
        rs.ref_ids = got.ref_ids;
    }
    if (!written) {
        problem(head + error);
        return false;
    }
    const std::optional<std::uint64_t> refs = read_back(vm_.m, vm_.objects, r.struct_lines, got.entries, error);
    if (!refs) {
        problem(head + error);
        return false;
    }
    rs.root = got.root;
    rs.items = state::walk(vm_.m, rs.root);

    // The walk must meet the entries in the order the block lists them
    // (CKDiagOracle's Collect numbers them as its walk meets them). An
    // operation is not a walk position (its three parameters are), so the O
    // lines are left out of the expected order.
    std::map<std::uint32_t, std::uint32_t> line_of;  // entry number -> structure entry #n
    std::vector<std::uint32_t> expect;
    for (std::size_t n = 0; n < got.entries.size(); ++n) {
        line_of[got.entries[n].index] = static_cast<std::uint32_t>(n);
        if (vm_.m.kind(got.entries[n]) != pg::Kind::Operation)
            expect.push_back(static_cast<std::uint32_t>(n));
    }
    std::vector<std::uint32_t> met;
    std::vector<bool> seen(got.entries.size(), false);
    rs.flags_item.assign(vm_.m.entry_count(), -1);
    rs.opaque.assign(rs.items.size(), false);
    for (std::size_t i = 0; i < rs.items.size(); ++i) {
        const state::ItemRef& it = rs.items[i];
        const auto n = line_of.find(it.entry.index);
        if (!vm_.m.kind(it.entry) || n == line_of.end())
            continue;  // empty, stale, or an object outside the block
        if (it.kind == state::ItemKind::BehaviorFlags && rs.flags_item[it.entry.index] < 0)
            rs.flags_item[it.entry.index] = static_cast<std::int32_t>(i);
        if (is_value_kind(static_cast<int>(it.kind))) {
            if (const pg::Param* p = vm_.m.param(vm_.m.as_param(it.entry))) {
                const auto t = types_.find({p->type.d1, p->type.d2});
                rs.opaque[i] = t != types_.end() && t->second;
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
            if (n != num && other.installed && state::walk(vm_.m, other.root) != other.items)
                problem(head + "the block changed the walk of root " + std::to_string(n));
        }
    }

    if (vm_.store.script(rs.root) && !rebuild) {
        problem(head + "the root has state the install did not expect");
        return false;
    }
    if (rebuild) {
        ++s_.store_rebuilds;
        vm_.store = state::Store{};
        for (auto& [n, other] : roots_) {
            if (n != num && !other.installed)
                continue;
            if (!vm_.store.add_script(vm_.m, n == num ? rs.root : other.root)) {
                problem(head + "the store refuses root " + std::to_string(n));
                return false;
            }
        }
        for (const auto& [n, items] : kept) {
            const RootState& other = roots_.at(n);
            for (std::size_t i = 0; i < items.size(); ++i) {
                if (!state::load_item(vm_.m, vm_.store, other.items[i], items[i].value)) {
                    problem(head + "root " + std::to_string(n) + " item " + std::to_string(i) +
                            " cannot take its value back");
                    return false;
                }
            }
        }
    } else if (!vm_.store.add_script(vm_.m, rs.root)) {
        problem(head + "the store refuses the root");
        return false;
    }

    for (std::size_t i = 0; i < r.mirror.size(); ++i) {
        if (!load(rs, i, r.mirror[i].value)) {
            problem(head + "item " + std::to_string(i) + " cannot take its value " + hex_text(r.mirror[i].value));
            return false;
        }
    }
    const std::optional<std::vector<state::Item>> mir = state::mirror(vm_.m, vm_.store, rs.root);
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
    if (const std::string v = object_table_violation(vm_.m, vm_.objects, s_.table_entries_checked); !v.empty()) {
        problem(head + v);
        return false;
    }
    ++s_.struct_ok;
    s_.refs_read_back += *refs;
    rs.installed = true;
    return true;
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
// compared before they are written.
void Replayer::check_start(const Record& r, RootState& rs, const std::map<std::uint32_t, Bytes>& before_x) {
    constexpr std::uint32_t Elf = pg::behavior_flags::ExecutedLastFrame;
    std::optional<std::vector<state::Item>> mir = state::mirror(vm_.m, vm_.store, rs.root);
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
        if (rs.kinds[i] != 0)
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
        if (have[i] == rs.expected[i])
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
    const std::uint64_t start_diffs = s_.diff_start;
    // The start state. A structure block was loaded by pass 0; a root the
    // store followed gets its x lines; after a difference or a record not
    // replayed, the whole state is loaded again.
    if (r.has_struct) {
        ++s_.ff_struct_records;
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
    rec_ = &r;
    root_ = &rs;
    cursor_ = 0;
    diverged_ = false;
    divergence_.clear();
    const std::int32_t ret = vm_.interp.execute(rs.root);
    rec_ = nullptr;
    root_ = nullptr;

    bool differs = s_.diff_start != start_diffs;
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
    const std::optional<std::vector<state::Item>> got = state::mirror(vm_.m, vm_.store, rs.root);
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
        install(r, it->first, rs);
        rs.kinds.clear();
        rs.expected.clear();
        for (MirrorItem& item : r.mirror) {
            rs.kinds.push_back(item.kind);
            rs.expected.push_back(std::move(item.value));
        }
        rs.known = true;
        rs.synced = rs.installed;  // pass 0 loaded exactly this mirror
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
            // gone: ~CKBehavior destroyed the script and what it holds; last:
            // its CK_ID went to another object (or the trace ends). Either way
            // its objects leave the VM.
            if (parts[2] == "gone" || parts[2] == "last")
                release(rs);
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
    s_.vm_entries = vm_.m.entry_count();
    s_.vm_objects = vm_.objects.size();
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
    line("  start: %llu records held otherwise in the store at their start (%llu items)", ull(s.diff_start),
         ull(s.diff_start_items));
    line("not compared: break %llu, edited %llu, end - %llu, after final %llu, call -1 %llu, nested in= %llu, "
         "no program %llu; drop %llu, untraced %llu",
         ull(s.nc_break), ull(s.nc_edited), ull(s.nc_end_dash), ull(s.nc_after_final), ull(s.nc_call_outside),
         ull(s.nc_nested), ull(s.nc_no_program), ull(s.drops), ull(s.untraced));
    line("vm: %llu entry numbers, %llu objects in the table at the end; %llu store rebuilds; %llu shared walk "
         "entries, %llu references to another root's walk entry, %llu floating objects adopted by a walk; %llu "
         "releases, %llu entries freed",
         ull(s.vm_entries), ull(s.vm_objects), ull(s.store_rebuilds), ull(s.shared_entries), ull(s.cross_root_refs),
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
