#include "reck2/own/script_state.hpp"

#include <algorithm>
#include <bit>
#include <cstring>

#include "reck2/codec/binary.hpp"

namespace reck2::own {

using program::Kind;
using program::Ref;

namespace {

// Of the values, whose bytes are CK's: a big-endian machine would have to know the fields of every type.
static_assert(std::endian::native == std::endian::little);

constexpr std::uint32_t Magic = 0x53324B52;  // "RK2S"
constexpr std::uint32_t Format = 1;
constexpr std::uint32_t NoText = 0xFFFFFFFF;
constexpr std::uint32_t Waits = 1u << 16;

std::size_t filled(std::size_t bytes) {
    return (bytes + sizeof(std::uint32_t) - 1) / sizeof(std::uint32_t) * sizeof(std::uint32_t);
}

// Walks one script after another: the entries of each in the order its lists give, each once, with a number.
class Walk {
public:
    explicit Walk(const program::Module& m) : m_(m), met_(m.entry_count()) {}

    ScriptOutline script(program::BehaviorId root) {
        ++script_;
        entries_.clear();
        words_.clear();
        meet(root);
        for (std::size_t i = 0; i < entries_.size(); ++i)  // which grows
            if (const program::Behavior* const b = m_.behavior(m_.as_behavior(entries_[i])))
                meet_all(*b);
        put(static_cast<std::uint32_t>(entries_.size()));
        for (const Ref e : entries_)
            describe(e);
        return {root, codec::hash(words_), entries_};
    }
    // In any script so far.
    bool walked(std::uint32_t entry) const { return met_[entry].script != 0; }

private:
    struct Met {
        std::uint32_t script = 0;  // the last that has the entry, counted from 1
        std::uint32_t number = 0;  // there
    };
    bool here(Ref e) const { return m_.kind(e) && met_[e.index].script == script_; }

    void meet(Ref e) {
        if (!m_.kind(e) || here(e))
            return;
        met_[e.index] = {script_, static_cast<std::uint32_t>(entries_.size())};
        entries_.push_back(e);
    }
    void meet_all(const program::Behavior& b) {
        const auto each = [this](const auto& list) {
            for (const Ref e : list)
                meet(e);
        };
        each(b.inputs);
        each(b.outputs);
        meet(b.target);
        each(b.input_params);
        each(b.output_params);
        each(b.local_params);
        each(b.links);
        for (const program::OperationId id : b.operations)
            if (const program::Operation* const o = m_.operation(id)) {
                meet(id);
                meet(o->in1);
                meet(o->in2);
                meet(o->out);
            }
        each(b.children);
    }

    void put(std::uint32_t word) { words_.push_back(word); }
    void put(program::Guid guid) {
        put(guid.d1);
        put(guid.d2);
    }
    // Entries outside the script count as none.
    void put(Ref e) { put(here(e) ? met_[e.index].number : program::NoIndex); }
    template <typename T>
    void put(const std::vector<T>& list) {
        put(static_cast<std::uint32_t>(list.size()));
        for (const T e : list)
            put(Ref(e));
    }
    void describe(Ref e) {
        const Kind kind = *m_.kind(e);
        put(static_cast<std::uint32_t>(kind));
        switch (kind) {
        case Kind::Behavior: {
            const program::Behavior& b = *m_.behavior(m_.as_behavior(e));
            const program::Prototype* const p = m_.prototype(b.prototype);
            put(static_cast<std::uint32_t>(b.kind));
            put(static_cast<std::uint32_t>(b.priority));
            put(p ? p->guid : program::Guid{});
            put(p ? p->version : 0);
            put(b.inputs);
            put(b.outputs);
            put(b.target);
            put(b.input_params);
            put(b.output_params);
            put(b.local_params);
            put(b.links);
            put(b.operations);
            put(b.children);
            break;
        }
        case Kind::Io: put(m_.io(m_.as_io(e))->links); break;
        case Kind::Link: {
            const program::Link& l = *m_.link(m_.as_link(e));
            put(l.start);
            put(l.end);
            put(static_cast<std::uint32_t>(l.initial_delay));
            break;
        }
        case Kind::ParamIn: {
            const program::ParamIn& p = *m_.param_in(m_.as_param_in(e));
            put(p.type);
            put(p.source);
            break;
        }
        case Kind::Param: {
            const program::Param& p = *m_.param(m_.as_param(e));
            put(static_cast<std::uint32_t>(p.cls));
            put(p.type);
            put(p.destinations);
            break;
        }
        case Kind::Operation: put(m_.operation(m_.as_operation(e))->operation); break;
        case Kind::Prototype: break;
        }
    }

    const program::Module& m_;
    std::vector<Met> met_;  // by entry number
    std::uint32_t script_ = 0;
    std::vector<Ref> entries_;
    std::vector<std::uint32_t> words_;
};

std::uint32_t object_of(const program::Module& m, Ref e) {
    switch (m.kind(e).value_or(Kind::Prototype)) {
    case Kind::Behavior: return m.behavior(m.as_behavior(e))->object_id;
    case Kind::Io: return m.io(m.as_io(e))->object_id;
    case Kind::Link: return m.link(m.as_link(e))->object_id;
    case Kind::ParamIn: return m.param_in(m.as_param_in(e))->object_id;
    case Kind::Param: return m.param(m.as_param(e))->object_id;
    case Kind::Operation: return m.operation(m.as_operation(e))->object_id;
    case Kind::Prototype: break;
    }
    return 0;
}

program::Guid type_of(const program::Module& m, Ref e) {
    if (const program::Param* const p = m.param(m.as_param(e)))
        return p->type;
    const program::ParamIn* const p = m.param_in(m.as_param_in(e));
    return p ? p->type : program::Guid{};
}

bool is_null(const ParamValue& v) {
    return std::ranges::all_of(v.bytes(), [](std::uint8_t byte) { return byte == 0; });
}

// The text in `bytes` in other words. The value keeps the room it has after its text; what stood there does not count.
template <typename Change>
std::vector<std::uint8_t> reworded(std::span<const std::uint8_t> bytes, Change change) {
    const auto end = std::ranges::find(bytes, 0);
    const std::string old(bytes.begin(), end), text = change(old);
    std::vector<std::uint8_t> all(bytes.size() + text.size() - old.size());
    std::ranges::copy(text, all.begin());
    return all;
}

void write_value(StateWriter& out, const ParamValue& v, program::Guid type) {
    out.word(static_cast<std::uint32_t>(v.kind));
    if (v.kind == ValueKind::Address) {
        out.word(is_null(v) ? 1 : 0);
        return;
    }
    const std::span<std::uint8_t> bytes = v.bytes();
    const Named::What what = out.world().what(type);
    if (what == Named::What::Text) {
        const std::vector<std::uint8_t> text =
            reworded(bytes, [&](const std::string& t) { return out.world().written(t); });
        out.word(static_cast<std::uint32_t>(text.size()));
        out.bytes(text);
        return;
    }
    out.word(static_cast<std::uint32_t>(bytes.size()));
    if (what == Named::What::Number || bytes.size() % sizeof(std::uint32_t) != 0) {
        out.bytes(bytes);
    } else {
        for (std::size_t i = 0; i < bytes.size(); i += sizeof(std::uint32_t)) {
            std::uint32_t number = 0;
            std::memcpy(&number, bytes.data() + i, sizeof number);
            out.name(what, number);
        }
    }
}

void write_entry(StateWriter& out, const Scripts& s, Ref e) {
    const program::Module& m = s.module;
    switch (*m.kind(e)) {
    case Kind::Behavior: out.word(s.nodes.find(m.as_behavior(e))->flags()); break;
    case Kind::Io: out.word(*s.nodes.port(m.as_io(e))); break;
    case Kind::Link: {
        const Countdown& c = *s.nodes.countdown(m.as_link(e));
        out.word(static_cast<std::uint16_t>(c.left) | (c.waiting ? Waits : 0));
        break;
    }
    case Kind::ParamIn: out.word(*s.nodes.bits(m.as_param_in(e))); break;
    case Kind::Param: {
        const ParamValue& v = *s.nodes.value(m.as_param(e));
        out.word(v.bits);
        write_value(out, v, type_of(m, e));
        break;
    }
    case Kind::Operation:
    case Kind::Prototype: break;
    }
}

class Reading {
public:
    Reading(StateReader& in, Scripts& scripts, const StateOutline& here, Pass pass)
        : in_(in), m_(scripts.module), nodes_(scripts.nodes), here_(here), pass_(pass) {}

    void run() {
        const std::uint32_t scripts = in_.word();
        if (scripts != here_.scripts.size())
            in_.refuse(std::to_string(scripts) + " scripts are written, " + std::to_string(here_.scripts.size()) + " are here");
        std::map<std::uint32_t, const ScriptOutline*> by_object;
        for (const ScriptOutline& script : here_.scripts)
            by_object.emplace(object_of(m_, script.root), &script);
        for (std::uint32_t n = 0; n < scripts && in_.good(); ++n) {
            const auto it = by_object.find(in_.name(Named::What::Object));
            std::uint64_t key = in_.word();
            key |= std::uint64_t{in_.word()} << 32;
            if (!in_.good())
                break;
            if (it == by_object.end()) {
                in_.refuse("a script that is written is none here");
                break;
            }
            const ScriptOutline& script = *it->second;
            if (script.key != key)
                in_.refuse(called(script.root) + " has another structure");
            for (const Ref e : script.entries)
                entry(e);
            by_object.erase(it);  // each once
        }
        loose();
    }

private:
    void loose() {
        const std::uint32_t count = in_.word();
        if (in_.good() && count != here_.loose.size())
            in_.refuse(std::to_string(count) + " entries outside scripts are written, " + std::to_string(here_.loose.size()) +
                       " are here");
        std::map<std::uint32_t, Ref> by_object;
        for (const Ref e : here_.loose)
            by_object.emplace(object_of(m_, e), e);
        for (std::uint32_t n = 0; n < count && in_.good(); ++n) {
            const auto it = by_object.find(in_.name(Named::What::Object));
            const std::uint32_t d1 = in_.word();
            const std::uint32_t d2 = in_.word();
            if (!in_.good())
                break;
            if (it == by_object.end() || type_of(m_, it->second) != program::Guid{d1, d2}) {
                in_.refuse("an entry outside scripts is none here, or of another type");
                break;
            }
            entry(it->second);
            by_object.erase(it);
        }
    }

    // A word none of whose bits is outside `mask`.
    std::uint32_t bits(std::uint32_t mask, Ref e) {
        const std::uint32_t word = in_.word();
        if ((word & ~mask) != 0)
            in_.refuse(called(e) + ": bits that are no state");
        return word;
    }

    void entry(Ref e) {
        if (!in_.good())
            return;
        switch (*m_.kind(e)) {
        case Kind::Behavior: {
            const std::uint32_t flags = bits(program::behavior_flags::StateMask, e);
            if (const Node* const node = nodes_.find(m_.as_behavior(e)); writes()) {
                node->drop_flags(program::behavior_flags::StateMask);
                node->add_flags(flags);
            }
            break;
        }
        case Kind::Io: put(bits(PortActive, e), nodes_.port(m_.as_io(e))); break;
        case Kind::Link: {
            const std::uint32_t word = bits(Waits | 0xFFFF, e);
            put({static_cast<std::int16_t>(static_cast<std::uint16_t>(word)), static_cast<std::uint16_t>(word >> 16)},
                nodes_.countdown(m_.as_link(e)));
            break;
        }
        case Kind::ParamIn:
            put(bits(program::object_flags::state_mask(Kind::ParamIn), e), nodes_.bits(m_.as_param_in(e)));
            break;
        case Kind::Param:
            put(bits(program::object_flags::state_mask(Kind::Param), e), &nodes_.value(m_.as_param(e))->bits);
            value(e, *nodes_.value(m_.as_param(e)));
            break;
        case Kind::Operation:
        case Kind::Prototype: break;
        }
    }
    bool writes() const { return pass_ == Pass::Write && in_.good(); }
    template <typename T>
    void put(T state, T* at) {
        if (writes())
            *at = state;
    }

    void value(Ref e, const ParamValue& v) {
        if (in_.word() != static_cast<std::uint32_t>(v.kind)) {
            in_.refuse(called(e) + ": its type keeps its values in another way");
            return;
        }
        const std::uint32_t size = in_.word();  // of an address: whether it is null
        if (v.kind == ValueKind::Address) {
            if (in_.good() && pass_ != Pass::Values && (size != 0) != is_null(v))
                in_.refuse(called(e) + ": an address, " + (size != 0 ? "written as null" : "which nobody has made here"));
            return;
        }
        if (v.kind == ValueKind::Fixed && size != static_cast<std::uint32_t>(v.size))
            in_.refuse(called(e) + ": a value of another size");
        const Named::What what = in_.world().what(type_of(m_, e));
        std::vector<std::uint8_t> bytes;
        if (what == Named::What::Number || what == Named::What::Text || size % sizeof(std::uint32_t) != 0) {
            const std::span<const std::uint8_t> written = in_.bytes(size);
            bytes = what == Named::What::Text
                        ? reworded(written, [&](const std::string& t) { return in_.world().here(t); })
                        : std::vector<std::uint8_t>(written.begin(), written.end());
        } else {
            for (std::uint32_t i = 0; i < size && in_.good(); i += sizeof(std::uint32_t)) {
                const std::uint32_t number = in_.name(what);
                const auto* const at = reinterpret_cast<const std::uint8_t*>(&number);
                bytes.insert(bytes.end(), at, at + sizeof number);
            }
        }
        if (pass_ != Pass::Check && in_.good())
            nodes_.assign(m_.as_param(e), bytes);
    }

    std::string called(Ref e) const {
        const program::Behavior* const b = m_.behavior(m_.as_behavior(e));
        const program::Param* const p = m_.param(m_.as_param(e));
        const program::Name& name = b ? b->name : p ? p->name : std::nullopt;
        return "object " + std::to_string(object_of(m_, e)) + (name ? " (" + *name + ")" : "");
    }

    StateReader& in_;
    const program::Module& m_;
    Nodes& nodes_;
    const StateOutline& here_;
    Pass pass_;
};

}  // namespace

std::uint64_t structure_key(const program::Module& m, program::BehaviorId root) {
    return Walk(m).script(root).key;
}

StateOutline::StateOutline(const Scripts& s) : edits_(s.module.edits()), turnover_(s.nodes.turnover()) {
    const program::Module& m = s.module;
    const auto by_object = [&m](Ref e) { return object_of(m, e); };
    std::vector<program::BehaviorId> roots;
    for (std::uint32_t i = 0; i < m.entry_count(); ++i)
        if (const program::BehaviorId id = m.as_behavior(m.entry(i)); id && !m.behavior(id)->parent)
            roots.push_back(id);
    std::ranges::sort(roots, {}, by_object);
    Walk walk(m);
    scripts.reserve(roots.size());
    for (const program::BehaviorId root : roots)
        scripts.push_back(walk.script(root));
    for (std::uint32_t i = 0; i < m.entry_count(); ++i)
        if (const Kind kind = m.kind(m.entry(i)).value_or(Kind::Prototype);
            !walk.walked(i) && kind != Kind::Prototype && kind != Kind::Operation)
            loose.push_back(m.entry(i));
    std::ranges::sort(loose, {}, by_object);
}

bool StateOutline::of(const Scripts& s) const {
    return edits_ == s.module.edits() && turnover_ == s.nodes.turnover();
}

void StateWriter::word(std::uint32_t value) {
    const auto* const at = reinterpret_cast<const std::uint8_t*>(&value);
    out_.insert(out_.end(), at, at + sizeof value);
}

void StateWriter::bytes(std::span<const std::uint8_t> bytes) {
    out_.insert(out_.end(), bytes.begin(), bytes.end());
    out_.resize(filled(out_.size()));
}

void StateWriter::text(const program::Name& text) {
    word(text ? static_cast<std::uint32_t>(text->size()) : NoText);
    if (text)
        bytes(std::span(reinterpret_cast<const std::uint8_t*>(text->data()), text->size()));
}

void StateWriter::name(Named::What what, std::uint32_t number) {
    const auto [it, first] = numbers_.try_emplace({what, number}, static_cast<std::uint32_t>(names_.size()));
    if (first)
        names_.push_back(world_.name(what, number));
    word(it->second);
}

std::vector<std::uint8_t> StateWriter::finish(const std::string& needs) const {
    StateWriter all(world_);
    all.word(Magic);
    all.word(Format);
    all.text(needs);
    all.word(static_cast<std::uint32_t>(names_.size()));
    for (const Named& n : names_) {
        all.word(static_cast<std::uint32_t>(n.what));
        all.word(n.object_class);
        all.text(n.name);
        all.word(n.number);
    }
    all.bytes(out_);
    return std::move(all.out_);
}

StateReader::StateReader(World& world, const std::string& needs, std::span<const std::uint8_t> bytes)
    : world_(world), in_(bytes) {
    if (word() != Magic || word() != Format) {
        refuse("not the scripts' state, or of another format");
        return;
    }
    if (const program::Name written = text(); good() && written != needs)
        refuse("made for a host that needs '" + written.value_or("") + "'; this one needs '" + needs + "'");
    const std::uint32_t count = word();
    for (std::uint32_t i = 0; i < count && good(); ++i) {
        Named n;
        n.what = static_cast<Named::What>(word());
        n.object_class = word();
        n.name = text();
        n.number = word();
        const std::optional<std::uint32_t> here = n.what == Named::What::Number ? n.number : world_.number(n);
        if (!here)
            refuse("nothing here is called '" + n.name.value_or("") + "' (class " + std::to_string(n.object_class) + ", " +
                   std::to_string(n.number) + " before it)");
        names_.push_back({n.what, here.value_or(0)});
    }
}

std::uint32_t StateReader::word() {
    std::uint32_t value = 0;
    if (const std::span<const std::uint8_t> at = bytes(sizeof value); !at.empty())
        std::memcpy(&value, at.data(), sizeof value);
    return value;
}

std::span<const std::uint8_t> StateReader::bytes(std::size_t size) {
    if (good() && size > in_.size())
        refuse("the bytes end too early");
    if (!good())
        return {};
    const std::span<const std::uint8_t> at = in_.first(size);
    in_ = in_.subspan(std::min(filled(size), in_.size()));
    return at;
}

program::Name StateReader::text() {
    const std::uint32_t size = word();
    if (!good() || size == NoText)
        return {};
    const std::span<const std::uint8_t> at = bytes(size);
    return std::string(at.begin(), at.end());
}

std::uint32_t StateReader::name(Named::What what) {
    const std::uint32_t i = word();
    if (good() && (i >= names_.size() || (names_[i].what != what && names_[i].what != Named::What::Number)))
        refuse("a name of another kind than its place asks for");
    return good() ? names_[i].number : 0;
}

void StateReader::refuse(std::string why) {
    if (good())
        why_ = std::move(why);
}

void write_state(StateWriter& out, const Scripts& s) {
    const StateOutline all(s);
    out.word(static_cast<std::uint32_t>(all.scripts.size()));
    for (const ScriptOutline& script : all.scripts) {
        out.name(Named::What::Object, object_of(s.module, script.root));
        out.word(static_cast<std::uint32_t>(script.key));
        out.word(static_cast<std::uint32_t>(script.key >> 32));
        for (const Ref e : script.entries)
            write_entry(out, s, e);
    }
    out.word(static_cast<std::uint32_t>(all.loose.size()));
    for (const Ref e : all.loose) {
        const program::Guid type = type_of(s.module, e);
        out.name(Named::What::Object, object_of(s.module, e));
        out.word(type.d1);
        out.word(type.d2);
        write_entry(out, s, e);
    }
}

void read_state(StateReader& in, Scripts& scripts, const StateOutline& here, Pass pass) {
    Reading(in, scripts, here, pass).run();
}

}  // namespace reck2::own
