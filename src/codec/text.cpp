#include "reck2/codec/text.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace reck2::codec {

using namespace program;

namespace {

class Out {
public:
    explicit Out(const Module& m) : m_(m) {}

    Out& text(std::string_view s) {
        s_ += s;
        return *this;
    }
    Out& num(std::uint32_t v) {
        s_ += std::to_string(v);
        return *this;
    }
    Out& signed_num(std::int32_t v) {
        s_ += std::to_string(v);
        return *this;
    }
    Out& hex(std::uint32_t v) {
        static constexpr char Digits[] = "0123456789abcdef";
        s_ += "0x";
        for (int shift = 28; shift >= 0; shift -= 4)
            s_ += Digits[(v >> shift) & 0xF];
        return *this;
    }
    Out& guid(Guid g) {
        text("{").hex(g.d1).text(",").hex(g.d2).text("}");
        return *this;
    }
    // NULL is `null`; otherwise quoted, with every byte outside printable
    // ASCII escaped (CK names are bytes in the game's code page, not UTF-8).
    Out& name(const Name& n) {
        if (!n)
            return text("null");
        static constexpr char Digits[] = "0123456789abcdef";
        s_ += '"';
        for (const char c : *n) {
            const auto b = static_cast<unsigned char>(c);
            if (b == '"' || b == '\\') {
                s_ += '\\';
                s_ += c;
            } else if (b >= 0x20 && b < 0x7F) {
                s_ += c;
            } else {
                s_ += "\\x";
                s_ += Digits[b >> 4];
                s_ += Digits[b & 0xF];
            }
        }
        s_ += '"';
        return *this;
    }
    // `-` for none, `%n` for a live entry, `%n!gG` for a stale handle (its
    // number was freed or reused since).
    template <typename H>
    Out& ref(H h) {
        if (h.index == NoIndex)
            return text("-");
        text("%").num(h.index);
        if (!m_.entry(h.index) || m_.generation(h.index) != h.generation)
            text("!g").num(h.generation);
        return *this;
    }
    template <typename H>
    Out& list(std::string_view label, const std::vector<H>& handles) {
        text(" ").text(label).text("=[");
        for (std::size_t i = 0; i < handles.size(); ++i) {
            if (i > 0)
                text(" ");
            ref(handles[i]);
        }
        return text("]");
    }
    Out& kernel(const Kernel& k) {
        if (!k.prototype && k.host == 0)
            return text("-");
        if (k.prototype)
            ref(k.prototype);
        if (k.prototype && k.host != 0)
            text("+");
        if (k.host != 0)
            text("host:").num(k.host);
        return *this;
    }

    // Kind word, name, and the fields every CKObject entry has.
    template <typename T>
    Out& head(std::uint32_t number, std::string_view kind, const T& e) {
        text("%").num(number).text(" ").text(kind).text(" ").name(e.name);
        const std::uint32_t gen = m_.generation(number);
        if (gen != 1)
            text(" gen=").num(gen);
        text(" id=").num(e.object_id).text(" oflags=").hex(e.object_flags);
        return *this;
    }

    std::string take() { return std::move(s_); }

private:
    const Module& m_;
    std::string s_;
};

void entry(Out& o, const Module& m, std::uint32_t n) {
    const Ref r = m.entry(n);
    if (!r) {
        o.text("%").num(n).text(" free gen=").num(m.generation(n)).text("\n");
        return;
    }
    switch (*m.kind(r)) {
    case Kind::Behavior: {
        const Behavior& b = *m.behavior(m.as_behavior(r));
        const bool graph = b.kind == BehaviorKind::Graph;
        o.head(n, graph ? "graph" : "function", b);
        o.text(" flags=").hex(b.flags).text(" priority=").signed_num(b.priority);
        o.text(" class=").num(b.compatible_class).text(" owner=").num(b.owner_object);
        o.text(" version=").num(b.structure_version).text(" parent=").ref(b.parent);
        o.text(" target=").ref(b.target).text("\n   ");
        o.list("inputs", b.inputs).list("outputs", b.outputs).list("pins", b.input_params);
        o.list("pouts", b.output_params).list("locals", b.local_params).text("\n   ");
        // Both kinds show both sets of fields: UseGraph / UseFunction clear
        // the other side, but low-level access can leave values there, and
        // the dump hides nothing the module holds.
        o.list("children", b.children).list("links", b.links).list("operations", b.operations);
        o.text("\n    prototype=").ref(b.prototype).text(" binding=").ref(b.binding);
        o.text(" function=").kernel(b.function).text(" callback=").kernel(b.callback).text("\n");
        break;
    }
    case Kind::Io: {
        const Io& io = *m.io(m.as_io(r));
        o.head(n, "io", io).text(" owner=").ref(io.owner).list("links", io.links).text("\n");
        break;
    }
    case Kind::Link: {
        const Link& l = *m.link(m.as_link(r));
        o.head(n, "link", l).text(" start=").ref(l.start).text(" end=").ref(l.end);
        o.text(" delay=").signed_num(l.initial_delay).text("\n");
        break;
    }
    case Kind::ParamIn: {
        const ParamIn& p = *m.param_in(m.as_param_in(r));
        o.head(n, "pin", p).text(" type=").guid(p.type).text(" owner=").ref(p.owner);
        o.text(p.is_shared() ? " shares=" : " source=").ref(p.source).text("\n");
        break;
    }
    case Kind::Param: {
        const Param& p = *m.param(m.as_param(r));
        o.head(n, p.cls == ParamClass::Out ? "pout" : "local", p).text(" type=").guid(p.type);
        o.text(" owner=").ref(p.owner);
        // A local has no destinations in CK, but raw access can put some
        // there; show them then.
        if (p.cls == ParamClass::Out || !p.destinations.empty())
            o.list("destinations", p.destinations);
        o.text("\n");
        break;
    }
    case Kind::Operation: {
        const Operation& op = *m.operation(m.as_operation(r));
        o.head(n, "operation", op).text(" guid=").guid(op.operation).text(" in1=").ref(op.in1);
        o.text(" in2=").ref(op.in2).text(" out=").ref(op.out).text(" owner=").ref(op.owner).text("\n");
        break;
    }
    case Kind::Prototype: {
        const Prototype& p = *m.prototype(PrototypeId{r.index, r.generation});
        o.text("%").num(n).text(" prototype ").guid(p.guid).text(" version=").hex(p.version);
        if (r.generation != 1)
            o.text(" gen=").num(r.generation);
        o.text("\n");
        break;
    }
    }
}

}  // namespace

std::string dump(const Module& m) {
    Out o(m);
    o.text("module numbers=").num(m.entry_count()).text(" free=[");
    for (std::size_t i = 0; i < m.free_numbers().size(); ++i)
        o.text(i > 0 ? " %" : "%").num(m.free_numbers()[i]);
    o.text("]\n");
    for (std::uint32_t n = 0; n < m.entry_count(); ++n)
        entry(o, m, n);
    for (const auto& [id, object] : m.objects())
        o.text("object ").num(id).text(" class=").num(object.class_id).text(" this=").guid(object.this_type).text("\n");
    for (const auto& [object, scripts] : m.all_scripts())
        o.text("scripts ").num(object).list("list", scripts).text("\n");
    const ClassHierarchy built_in;
    for (std::uint32_t cid = 0; cid < m.classes().end(); ++cid) {
        if (m.classes().parent_of(cid) != 0 && built_in.parent_of(cid) == 0)
            o.text("class ").num(cid).text(" parent=").num(m.classes().parent_of(cid)).text("\n");
    }
    return o.take();
}

}  // namespace reck2::codec
