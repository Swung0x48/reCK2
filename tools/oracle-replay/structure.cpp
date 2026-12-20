#include "structure.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>

#include "trace_lines.hpp"

namespace reck2::oracle {

namespace pg = reck2::program;

namespace {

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
// the walk, of which nothing else is known but, for a parameter, the type
// its X line gives (H9; none in older files). A parameter of class 3 is an
// output parameter, any other a local.
pg::Ref new_named_entry(pg::Module& m, pg::Kind kind, std::uint32_t cls, const pg::Name& nm, std::uint32_t id,
                        pg::Guid type) {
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
    case pg::Kind::ParamIn:
        name_it(m.param_in_mut(typed<pg::Kind::ParamIn>(e)));
        m.param_in_mut(typed<pg::Kind::ParamIn>(e))->type = type;
        break;
    case pg::Kind::Param:
        name_it(m.param_mut(typed<pg::Kind::Param>(e)));
        m.param_mut(typed<pg::Kind::Param>(e))->cls = cls == 3 ? pg::ParamClass::Out : pg::ParamClass::Local;
        m.param_mut(typed<pg::Kind::Param>(e))->type = type;
        break;
    case pg::Kind::Operation: name_it(m.operation_mut(typed<pg::Kind::Operation>(e))); break;
    case pg::Kind::Prototype: break;
    }
    return e;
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

}  // namespace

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

std::optional<pg::Kind> kind_of_tag(std::string_view tag) {
    if (tag == "B") return pg::Kind::Behavior;
    if (tag == "I") return pg::Kind::Io;
    if (tag == "L") return pg::Kind::Link;
    if (tag == "Pi") return pg::Kind::ParamIn;
    if (tag == "Po" || tag == "Pl") return pg::Kind::Param;
    if (tag == "O") return pg::Kind::Operation;
    return std::nullopt;
}

Holding StructureWriter::others(std::uint32_t id) const {
    Holding h;
    if (const auto it = holding_.find(id); it != holding_.end())
        h = it->second;
    if (std::find(previous_.walk_ids.begin(), previous_.walk_ids.end(), id) != previous_.walk_ids.end())
        --h.walk;
    if (std::find(previous_.ref_ids.begin(), previous_.ref_ids.end(), id) != previous_.ref_ids.end())
        --h.refs;
    return h;
}

pg::Ref StructureWriter::ref(std::string_view t) {
    std::uint32_t n = 0;
    if (t == "0")
        return {};
    if (t == "stale") {
        if (!stale_) {
            // Any freed number is a handle that resolves to nothing.
            const pg::Ref r = vm_.module.new_param_in({}, {});
            vm_.module.free_entry(r);
            stale_ = r;
        }
        return stale_;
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
        return vm_.objects.at(n).entry;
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
    pg::Module& m = vm_.module;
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
            b.function.host = hosts_.replay;
        } else if (kind == "function") {
            ++s_.fn_none_blocks;
        }
        if (cb == "proto")
            b.callback.prototype = pid;
        else if (cb == "host")
            b.callback.host = hosts_.callback;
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
    // module half written and the new entries, each in its CK_ID's table row,
    // held by no root; the root is then not installed.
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
            pg::Guid type;
            const std::optional<std::string_view> type_text = f.find("type");
            if (parts[1].size() < 2 || !dec(parts[1].substr(1), id) || !dec(f.get("class"), cls) ||
                !name(f.get("name"), nm) || (type_text && !guid(*type_text, type))) {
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
        if (it == vm_.objects.end() || !kind || vm_.module.kind(it->second.entry) == kind)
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
        vm_.module.free_entry(it->second.entry);
        vm_.objects.erase(it);
        ++s_.entries_freed;
    }

    // The entries: existing by CK_ID, or new.
    for (std::size_t n = 0; n < entries.size(); ++n) {
        const std::uint32_t id = out.walk_ids[n];
        const auto it = vm_.objects.find(id);
        if (it == vm_.objects.end()) {
            // The CK_ID goes in at once: a line fill() refuses below leaves
            // no live entry without its CK_ID's table row.
            entry_.push_back(new_named_entry(vm_.module, kinds[n], 0, {}, id, {}));
            vm_.objects[id] = {entry_.back(), nullptr};
            continue;
        }
        entry_.push_back(it->second.entry);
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
        pg::Guid type;
        Fields f = fields(outside[k], 2);
        name(f.get("name"), nm);
        if (const std::optional<std::string_view> t = f.find("type"))
            guid(*t, type);
        const pg::Ref e = new_named_entry(vm_.module, *kind, cls, nm, id, type);
        vm_.objects[id] = {e, nullptr};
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

std::optional<std::uint64_t> read_back(const pg::Module& m, const vm::ObjectTable& objects,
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
        return it != objects.end() && it->second.entry == h && object_id_of(m, h) == want && (!kind || m.kind(h) == kind);
    };
    std::uint64_t checked = 0;
    for (std::size_t n = 0; n < lines.size(); ++n) {
        const std::string head = "read-back, entry #" + std::to_string(n) + ": ";
        const auto it = objects.find(ids[n]);
        if (n >= entries.size() || m.kind(entries[n]) != kind_of_tag(lines[n][0]) ||
            object_id_of(m, entries[n]) != ids[n] || it == objects.end() || !(it->second.entry == entries[n])) {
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

std::string object_table_violation(const pg::Module& m, const vm::ObjectTable& objects,
                                   std::uint64_t& checked) {
    for (std::uint32_t i = 0; i < m.entry_count(); ++i) {
        const pg::Ref e = m.entry(i);
        if (!e || m.kind(e) == pg::Kind::Prototype)
            continue;
        const std::optional<std::uint32_t> id = object_id_of(m, e);
        const auto it = id ? objects.find(*id) : objects.end();
        if (it == objects.end() || !(it->second.entry == e))
            return "entry " + std::to_string(i) + " is not the object table's entry of its CK_ID";
        ++checked;
    }
    return {};
}

}  // namespace reck2::oracle
