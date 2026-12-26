#include "reck2/codec/binary.hpp"

#include <algorithm>
#include <cstddef>
#include <map>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace reck2::codec {

using namespace program;

namespace {

// ------------------------------------------------------------------ writing

class Writer {
public:
    // `numbers`: the module's entry count, the bound of a reference.
    explicit Writer(std::uint32_t numbers) : numbers_(numbers) {}

    void begin(Record kind) {
        start_ = words_.size();
        words_.push_back(static_cast<std::uint32_t>(kind));
    }

    // Closes the record: writes its length into the first word, or marks the
    // whole stream failed when it is too long.
    void end() {
        const std::size_t length = words_.size() - start_;
        if (length > MaxRecordWords) {
            failed_ = true;
            return;
        }
        words_[start_] |= static_cast<std::uint32_t>(length) << 16;
    }

    void u32(std::uint32_t w) { words_.push_back(w); }
    void i32(std::int32_t v) { words_.push_back(static_cast<std::uint32_t>(v)); }
    void guid(Guid g) {
        u32(g.d1);
        u32(g.d2);
    }
    // Every reference verbatim: number and generation, so a stale handle
    // stays stale and an empty one stays empty. A number the module never
    // handed out (only a hand-made handle can hold one) does not encode.
    template <typename H>
    void ref(H h) {
        if (h.index != NoIndex && h.index >= numbers_)
            failed_ = true;
        u32(h.index);
        u32(h.generation);
    }
    template <typename H>
    void list(const std::vector<H>& handles) {
        u32(static_cast<std::uint32_t>(handles.size()));
        for (const H& h : handles)
            ref(h);
    }
    void kernel(const Kernel& k) {
        ref(k.prototype);
        u32(k.host);
    }

    void fail() { failed_ = true; }
    bool failed() const { return failed_; }
    std::vector<std::uint32_t> take() { return std::move(words_); }

private:
    std::vector<std::uint32_t> words_;
    std::size_t start_ = 0;
    std::uint32_t numbers_;
    bool failed_ = false;
};

// Names, in the order of first use walking entries by number, so one module
// has one encoding.
class Strings {
public:
    std::uint32_t intern(const Name& name) {
        if (!name)
            return NullString;
        const auto [it, added] = index_.emplace(*name, static_cast<std::uint32_t>(order_.size()));
        if (added)
            order_.push_back(&it->first);
        return it->second;
    }
    const std::vector<const std::string*>& order() const { return order_; }

private:
    std::map<std::string, std::uint32_t> index_;
    std::vector<const std::string*> order_;  // keys of index_ (stable in a std::map)
};

// The fields every CKObject entry starts with.
template <typename T>
void object_head(Writer& w, Strings& s, std::uint32_t generation, const T& e) {
    w.u32(generation);
    w.u32(s.intern(e.name));
    w.u32(e.object_id);
    w.u32(e.object_flags);
}

// `free_position[n]`: where freed number n sits in the free list.
void write_entry(Writer& w, Strings& s, const Module& m, std::uint32_t number,
                 const std::vector<std::uint32_t>& free_position) {
    const Ref r = m.entry(number);
    const std::uint32_t gen = m.generation(number);
    if (!r) {
        w.begin(Record::Free);
        w.u32(gen);
        // Every freed number is in the free list (Module::free_entry); a
        // module that broke that does not encode.
        if (free_position[number] == NoIndex)
            w.fail();
        w.u32(free_position[number]);
        w.end();
        return;
    }
    switch (*m.kind(r)) {
    case Kind::Behavior: {
        const Behavior& b = *m.behavior(m.as_behavior(r));
        w.begin(Record::Behavior);
        object_head(w, s, gen, b);
        w.u32(static_cast<std::uint32_t>(b.kind));
        w.u32(b.flags);
        w.i32(b.priority);
        w.u32(b.compatible_class);
        w.u32(b.owner_object);
        w.ref(b.parent);
        w.ref(b.target);
        w.ref(b.prototype);
        w.ref(b.binding);
        w.kernel(b.function);
        w.kernel(b.callback);
        w.u32(b.structure_version);
        w.list(b.inputs);
        w.list(b.outputs);
        w.list(b.input_params);
        w.list(b.output_params);
        w.list(b.local_params);
        w.list(b.children);
        w.list(b.links);
        w.list(b.operations);
        break;
    }
    case Kind::Io: {
        const Io& io = *m.io(m.as_io(r));
        w.begin(Record::Io);
        object_head(w, s, gen, io);
        w.ref(io.owner);
        w.list(io.links);
        break;
    }
    case Kind::Link: {
        const Link& l = *m.link(m.as_link(r));
        w.begin(Record::Link);
        object_head(w, s, gen, l);
        w.ref(l.start);
        w.ref(l.end);
        w.i32(l.initial_delay);  // sign-extended
        break;
    }
    case Kind::ParamIn: {
        const ParamIn& p = *m.param_in(m.as_param_in(r));
        w.begin(Record::ParamIn);
        object_head(w, s, gen, p);
        w.guid(p.type);
        w.ref(p.owner);
        w.ref(p.source);
        break;
    }
    case Kind::Param: {
        const Param& p = *m.param(m.as_param(r));
        w.begin(Record::Param);
        object_head(w, s, gen, p);
        w.u32(static_cast<std::uint32_t>(p.cls));
        w.guid(p.type);
        w.ref(p.owner);
        w.list(p.destinations);
        break;
    }
    case Kind::Operation: {
        const Operation& op = *m.operation(m.as_operation(r));
        w.begin(Record::Operation);
        object_head(w, s, gen, op);
        w.guid(op.operation);
        w.ref(op.in1);
        w.ref(op.in2);
        w.ref(op.out);
        w.ref(op.owner);
        break;
    }
    case Kind::Prototype: {
        const Prototype& p = *m.prototype(PrototypeId{r.index, r.generation});
        w.begin(Record::Prototype);
        w.u32(gen);
        w.guid(p.guid);
        w.u32(p.version);
        break;
    }
    }
    w.end();
}

// ------------------------------------------------------------------ reading

// Reads the fields of one record. Reading past its end yields 0 and marks the
// record bad; so does a value that does not fit its field.
class Fields {
public:
    explicit Fields(std::span<const std::uint32_t> words, std::uint32_t numbers) : words_(words), numbers_(numbers) {}

    std::uint32_t u32() {
        if (pos_ >= words_.size()) {
            bad_ = true;
            return 0;
        }
        return words_[pos_++];
    }
    std::int32_t i32() { return static_cast<std::int32_t>(u32()); }
    std::int16_t i16() {
        const std::int32_t v = i32();
        if (static_cast<std::int16_t>(v) != v)
            bad_ = true;
        return static_cast<std::int16_t>(v);
    }
    Guid guid() {
        const std::uint32_t d1 = u32();
        return Guid{d1, u32()};
    }
    // A reference names a number of this module, or none (NoIndex).
    template <typename H>
    H ref() {
        H h;
        h.index = u32();
        h.generation = u32();
        if (h.index != NoIndex && h.index >= numbers_)
            bad_ = true;
        return h;
    }
    template <typename H>
    std::vector<H> list() {
        const std::uint32_t count = u32();
        // Two words per handle must still be there: never allocate from an
        // unchecked count.
        if (count > (words_.size() - pos_) / 2) {
            bad_ = true;
            return {};
        }
        std::vector<H> handles(count);
        for (H& h : handles)
            h = ref<H>();
        return handles;
    }
    Kernel kernel() {
        Kernel k;
        k.prototype = ref<PrototypeId>();
        k.host = u32();
        return k;
    }
    template <typename E>
    E enumerated(std::uint32_t count) {
        const std::uint32_t v = u32();
        if (v >= count)
            bad_ = true;
        return static_cast<E>(v);
    }

    // Every field read, none left over.
    bool ok() const { return !bad_ && pos_ == words_.size(); }

private:
    std::span<const std::uint32_t> words_;
    std::size_t pos_ = 0;
    std::uint32_t numbers_;
    bool bad_ = false;
};

struct Decoder {
    std::span<const std::uint32_t> words;
    std::size_t pos = 0;
    std::uint32_t numbers = 0;
    std::vector<std::string> strings;
    std::uint32_t string_count = 0;
    std::uint32_t strings_used = 0;

    // The next record: its kind and its words after the header word.
    bool next(Record& kind, std::span<const std::uint32_t>& body) {
        if (pos >= words.size())
            return false;
        const std::uint32_t head = words[pos];
        const std::uint32_t length = head >> 16;
        if (length == 0 || length > words.size() - pos)
            return false;
        kind = static_cast<Record>(head & 0xFFFF);
        body = words.subspan(pos + 1, length - 1);
        pos += length;
        return true;
    }

    Fields fields(std::span<const std::uint32_t> body) const { return Fields(body, numbers); }

    // False for a name that is none, or that has its first use before one that stands before it.
    template <typename T>
    bool object_head(Fields& f, std::uint32_t& generation, T& e) {
        generation = f.u32();
        const std::uint32_t s = f.u32();
        e.object_id = f.u32();
        e.object_flags = f.u32();
        if (s == NullString)
            return true;
        if (s > strings_used || s >= strings.size())
            return false;
        strings_used += s == strings_used;
        e.name = strings[s];
        return true;
    }
};

// A string record: the length in bytes, then the bytes, four to a word, low
// byte first, the last word padded with zero bytes.
std::optional<std::string> read_string(std::span<const std::uint32_t> body) {
    if (body.empty())
        return std::nullopt;
    const std::uint32_t length = body[0];
    // In 64 bits, so the check holds whatever the width of size_t.
    if ((std::uint64_t{length} + 3) / 4 != std::uint64_t{body.size() - 1})
        return std::nullopt;
    std::string s(length, '\0');
    for (std::uint32_t i = 0; i < length; ++i)
        s[i] = static_cast<char>((body[1 + i / 4] >> (8 * (i % 4))) & 0xFF);
    // The padding bytes are zero, so one string has one encoding.
    for (std::uint32_t i = length; i < (body.size() - 1) * 4; ++i) {
        if (((body[1 + i / 4] >> (8 * (i % 4))) & 0xFF) != 0)
            return std::nullopt;
    }
    return s;
}

// One entry record; false when it is not well formed.
bool read_entry(Decoder& d, Module& m, Record kind, std::span<const std::uint32_t> body,
                std::vector<std::pair<std::uint32_t, std::uint32_t>>& freed) {
    Fields f = d.fields(body);
    std::uint32_t gen = 0;
    Ref r;
    switch (kind) {
    case Record::Behavior: {
        Behavior b;
        if (!d.object_head(f, gen, b))
            return false;
        b.kind = f.enumerated<BehaviorKind>(2);
        b.flags = f.u32();
        b.priority = f.i32();
        b.compatible_class = f.u32();
        b.owner_object = f.u32();
        b.parent = f.ref<BehaviorId>();
        b.target = f.ref<ParamInId>();
        b.prototype = f.ref<PrototypeId>();
        b.binding = f.ref<PrototypeId>();
        b.function = f.kernel();
        b.callback = f.kernel();
        b.structure_version = f.u32();
        b.inputs = f.list<IoId>();
        b.outputs = f.list<IoId>();
        b.input_params = f.list<ParamInId>();
        b.output_params = f.list<ParamId>();
        b.local_params = f.list<ParamId>();
        b.children = f.list<BehaviorId>();
        b.links = f.list<LinkId>();
        b.operations = f.list<OperationId>();
        if (!f.ok())
            return false;
        r = m.restore(gen, std::move(b));
        break;
    }
    case Record::Io: {
        Io io;
        if (!d.object_head(f, gen, io))
            return false;
        io.owner = f.ref<BehaviorId>();
        io.links = f.list<LinkId>();
        if (!f.ok())
            return false;
        r = m.restore(gen, std::move(io));
        break;
    }
    case Record::Link: {
        Link l;
        if (!d.object_head(f, gen, l))
            return false;
        l.start = f.ref<IoId>();
        l.end = f.ref<IoId>();
        l.initial_delay = f.i16();
        if (!f.ok())
            return false;
        r = m.restore(gen, std::move(l));
        break;
    }
    case Record::ParamIn: {
        ParamIn p;
        if (!d.object_head(f, gen, p))
            return false;
        p.type = f.guid();
        p.owner = f.ref<Ref>();
        p.source = f.ref<Ref>();
        if (!f.ok())
            return false;
        r = m.restore(gen, std::move(p));
        break;
    }
    case Record::Param: {
        Param p;
        if (!d.object_head(f, gen, p))
            return false;
        p.cls = f.enumerated<ParamClass>(2);
        p.type = f.guid();
        p.owner = f.ref<Ref>();
        p.destinations = f.list<ParamId>();
        if (!f.ok())
            return false;
        r = m.restore(gen, std::move(p));
        break;
    }
    case Record::Operation: {
        Operation op;
        if (!d.object_head(f, gen, op))
            return false;
        op.operation = f.guid();
        op.in1 = f.ref<ParamInId>();
        op.in2 = f.ref<ParamInId>();
        op.out = f.ref<ParamId>();
        op.owner = f.ref<BehaviorId>();
        if (!f.ok())
            return false;
        r = m.restore(gen, std::move(op));
        break;
    }
    case Record::Prototype: {
        gen = f.u32();
        Prototype p;
        p.guid = f.guid();
        p.version = f.u32();
        if (!f.ok())
            return false;
        r = m.restore(gen, p);
        break;
    }
    case Record::Free: {
        gen = f.u32();
        const std::uint32_t position = f.u32();
        if (!f.ok() || !m.restore_free(gen))
            return false;
        freed.emplace_back(position, m.entry_count() - 1);
        return true;
    }
    default:
        return false;
    }
    return static_cast<bool>(r);
}

}  // namespace

std::optional<std::vector<std::uint32_t>> encode(const Module& m) {
    if (m.in_batch())
        return std::nullopt;

    const std::uint32_t numbers = m.entry_count();
    std::vector<std::uint32_t> free_position(numbers, NoIndex);
    for (std::size_t i = 0; i < m.free_numbers().size(); ++i)
        free_position[m.free_numbers()[i]] = static_cast<std::uint32_t>(i);

    // Entries first, into their own stream, so the string table is known.
    Strings strings;
    Writer entries(numbers);
    for (std::uint32_t n = 0; n < numbers; ++n)
        write_entry(entries, strings, m, n, free_position);

    // Only classes a plug-in added: the built-in ones come with every module.
    const ClassHierarchy built_in;
    std::vector<std::uint32_t> added_classes;
    for (std::uint32_t cid = 0; cid < m.classes().end(); ++cid) {
        if (m.classes().parent_of(cid) != 0 && built_in.parent_of(cid) == 0)
            added_classes.push_back(cid);
    }
    if (!added_classes.empty() && added_classes.back() > MaxClassId)
        return std::nullopt;

    // The header counts every section, so a cut stream never decodes.
    Writer w(numbers);
    w.begin(Record::Header);
    w.u32(Magic);
    w.u32(FormatVersion);
    w.u32(m.entry_count());
    w.u32(static_cast<std::uint32_t>(strings.order().size()));
    w.u32(static_cast<std::uint32_t>(m.objects().size()));
    w.u32(static_cast<std::uint32_t>(m.all_scripts().size()));
    w.u32(static_cast<std::uint32_t>(added_classes.size()));
    w.end();

    for (const std::string* s : strings.order()) {
        w.begin(Record::String);
        w.u32(static_cast<std::uint32_t>(s->size()));
        std::uint32_t word = 0;
        for (std::size_t i = 0; i < s->size(); ++i) {
            word |= static_cast<std::uint32_t>(static_cast<unsigned char>((*s)[i])) << (8 * (i % 4));
            if (i % 4 == 3) {
                w.u32(word);
                word = 0;
            }
        }
        if (s->size() % 4 != 0)
            w.u32(word);
        w.end();
        // A string longer than a record could also overflow the length word
        // itself; stop before writing more.
        if (w.failed())
            return std::nullopt;
    }

    if (entries.failed())
        return std::nullopt;
    std::vector<std::uint32_t> out = w.take();
    const std::vector<std::uint32_t> body = entries.take();
    out.insert(out.end(), body.begin(), body.end());

    Writer tail(numbers);
    for (const auto& [id, object] : m.objects()) {
        tail.begin(Record::Object);
        tail.u32(id);
        tail.u32(object.class_id);
        tail.guid(object.this_type);
        tail.end();
    }
    for (const auto& [object, scripts] : m.all_scripts()) {
        tail.begin(Record::Scripts);
        tail.u32(object);
        tail.list(scripts);
        tail.end();
    }
    for (const std::uint32_t cid : added_classes) {
        tail.begin(Record::Class);
        tail.u32(cid);
        tail.u32(m.classes().parent_of(cid));
        tail.end();
    }
    if (tail.failed())
        return std::nullopt;
    const std::vector<std::uint32_t> rest = tail.take();
    out.insert(out.end(), rest.begin(), rest.end());
    return out;
}

// One module, one encoding: words that are not exactly what the module encodes to are refused, so the hash of a decoded
// file is the hash of its module. What a record holds stands in the module as it is; the rest is checked on the way: every
// string once, all of them used, in the order of their first use, their padding zero (read_string); the sections in the
// order of their keys; the free list a list of all freed numbers; only added classes.
std::optional<Module> decode(std::span<const std::uint32_t> words) {
    Decoder d;
    d.words = words;
    Record kind{};
    std::span<const std::uint32_t> body;

    if (!d.next(kind, body) || kind != Record::Header)
        return std::nullopt;
    std::uint32_t object_count = 0;
    std::uint32_t script_list_count = 0;
    std::uint32_t class_count = 0;
    {
        Fields f(body, 0);
        const std::uint32_t magic = f.u32();
        const std::uint32_t version = f.u32();
        d.numbers = f.u32();
        d.string_count = f.u32();
        object_count = f.u32();
        script_list_count = f.u32();
        class_count = f.u32();
        if (!f.ok() || magic != Magic || version != FormatVersion)
            return std::nullopt;
        // Each string and each number takes a record of at least two words.
        const std::size_t left = words.size() - d.pos;
        if (d.string_count > left / 2 || d.numbers > left / 2)
            return std::nullopt;
    }

    d.strings.reserve(d.string_count);
    for (std::uint32_t i = 0; i < d.string_count; ++i) {
        if (!d.next(kind, body) || kind != Record::String)
            return std::nullopt;
        std::optional<std::string> s = read_string(body);
        if (!s)
            return std::nullopt;
        d.strings.emplace_back(std::move(*s));
    }
    if (std::unordered_set<std::string_view>(d.strings.begin(), d.strings.end()).size() != d.strings.size())
        return std::nullopt;

    Module m;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> freed;  // (position in the free list, number)
    for (std::uint32_t n = 0; n < d.numbers; ++n) {
        if (!d.next(kind, body) || !read_entry(d, m, kind, body, freed))
            return std::nullopt;
    }
    if (d.strings_used != d.string_count)
        return std::nullopt;
    std::vector<std::uint32_t> order(freed.size(), NoIndex);
    for (const auto& [position, number] : freed) {
        if (position >= order.size() || order[position] != NoIndex)
            return std::nullopt;
        order[position] = number;
    }
    if (!m.set_free_order(std::move(order)))
        return std::nullopt;

    // Objects, script lists, classes: each section in increasing key order.
    const auto next_key = [](std::int64_t& last, std::uint32_t key) { return key > std::exchange(last, std::int64_t{key}); };
    std::int64_t last_object = 0, last_list = -1, last_class = 0;  // there is no object 0, and no class
    for (std::uint32_t i = 0; i < object_count; ++i) {
        if (!d.next(kind, body) || kind != Record::Object)
            return std::nullopt;
        Fields f = d.fields(body);
        const std::uint32_t id = f.u32();
        WorldObject object;
        object.class_id = f.u32();
        object.this_type = f.guid();
        if (!f.ok() || !next_key(last_object, id))
            return std::nullopt;
        m.declare_object(id, object);
    }
    for (std::uint32_t i = 0; i < script_list_count; ++i) {
        if (!d.next(kind, body) || kind != Record::Scripts)
            return std::nullopt;
        Fields f = d.fields(body);
        const std::uint32_t object = f.u32();
        std::vector<BehaviorId> scripts = f.list<BehaviorId>();
        if (!f.ok() || !next_key(last_list, object))
            return std::nullopt;
        m.scripts_mut(object) = std::move(scripts);
    }
    std::vector<std::pair<std::uint32_t, std::uint32_t>> classes;
    for (std::uint32_t i = 0; i < class_count; ++i) {
        if (!d.next(kind, body) || kind != Record::Class)
            return std::nullopt;
        Fields f = d.fields(body);
        const std::uint32_t cid = f.u32();
        const std::uint32_t parent = f.u32();
        // The bound keeps a hostile id from sizing the class table.
        if (!f.ok() || cid > MaxClassId || parent > MaxClassId || !next_key(last_class, cid))
            return std::nullopt;
        classes.emplace_back(cid, parent);
    }
    if (d.pos != words.size())
        return std::nullopt;

    // A class must follow its parent into the table; parents can have higher
    // ids, so add in passes until nothing is left or nothing moves.
    while (!classes.empty()) {
        std::vector<std::pair<std::uint32_t, std::uint32_t>> waiting;
        for (const auto& c : classes) {
            if (!m.classes().add(c.first, c.second))
                waiting.push_back(c);
        }
        if (waiting.size() == classes.size())
            return std::nullopt;
        classes = std::move(waiting);
    }
    return m;
}

std::vector<std::uint8_t> to_bytes(std::span<const std::uint32_t> words) {
    std::vector<std::uint8_t> bytes;
    bytes.reserve(words.size() * 4);
    for (const std::uint32_t w : words) {
        for (int i = 0; i < 4; ++i)
            bytes.push_back(static_cast<std::uint8_t>((w >> (8 * i)) & 0xFF));
    }
    return bytes;
}

std::optional<std::vector<std::uint32_t>> from_bytes(std::span<const std::uint8_t> bytes) {
    if (bytes.size() % 4 != 0)
        return std::nullopt;
    std::vector<std::uint32_t> words(bytes.size() / 4);
    for (std::size_t i = 0; i < words.size(); ++i) {
        words[i] = static_cast<std::uint32_t>(bytes[4 * i]) | static_cast<std::uint32_t>(bytes[4 * i + 1]) << 8 |
                   static_cast<std::uint32_t>(bytes[4 * i + 2]) << 16 |
                   static_cast<std::uint32_t>(bytes[4 * i + 3]) << 24;
    }
    return words;
}

std::uint64_t hash(std::span<const std::uint32_t> words) {
    // FNV-1a, 64-bit (offset basis and prime from the FNV specification).
    std::uint64_t h = 0xcbf29ce484222325u;
    for (const std::uint32_t w : words) {
        for (int i = 0; i < 4; ++i) {
            h ^= (w >> (8 * i)) & 0xFF;
            h *= 0x100000001b3u;
        }
    }
    return h;
}

std::optional<std::uint64_t> hash(const Module& m) {
    const std::optional<std::vector<std::uint32_t>> words = encode(m);
    if (!words)
        return std::nullopt;
    return hash(*words);
}

}  // namespace reck2::codec
