#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "reck2/lean/text.hpp"
#include "reck2/program/flags.hpp"

namespace reck2::lean {

namespace {

namespace bf = program::behavior_flags;
namespace lf = program::link_old_flags;

// Which operands an instruction prints, in order.
enum class Form : std::uint8_t {
    None, Reg, Beh, BehFlags, RegBehFlags, Io, RegIo, LinkBits, Link, Pos, RegPos, Insert, Graph,
};

struct OpText {
    std::string_view name;
    Form form;
};

// By Op, in its order.
constexpr std::array<OpText, 22> OpTexts = {{
    {"stop", Form::None},
    {"ftst", Form::RegBehFlags},
    {"fset", Form::BehFlags},
    {"fclr", Form::BehFlags},
    {"iget", Form::RegIo},
    {"iset", Form::Io},
    {"iclr", Form::Io},
    {"lset", Form::LinkBits},
    {"lclr", Form::LinkBits},
    {"queue", Form::Link},
    {"delayed", Form::None},
    {"dany", Form::Reg},
    {"sclear", Form::None},
    {"push", Form::Beh},
    {"insert", Form::Insert},
    {"pop", Form::Pos},
    {"br", Form::Pos},
    {"brt", Form::RegPos},
    {"brf", Form::RegPos},
    {"callb", Form::Beh},
    {"callg", Form::Graph},
    {"ret", Form::None},
}};
static_assert(OpTexts.size() == static_cast<std::size_t>(Op::Ret) + 1);

struct BitName {
    std::uint32_t bit;
    std::string_view name;
};
constexpr std::array<BitName, 3> FlagNames = {{
    {bf::Active, "active"},
    {bf::WaitsForMessage, "waits"},
    {bf::Reserved0, "queued"},
}};
constexpr std::array<BitName, 1> LinkNames = {{{lf::TriggeredThisFrame, "triggered"}}};

std::string hex(std::uint32_t v) {
    static constexpr char Digits[] = "0123456789abcdef";
    std::string s = "0x";
    for (int shift = 28; shift >= 0; shift -= 4)
        s += Digits[(v >> shift) & 0xF];
    return s;
}

template <std::size_t N>
std::string bits(std::uint32_t mask, const std::array<BitName, N>& names) {
    std::string s;
    for (const BitName& n : names) {
        if ((mask & n.bit) == 0)
            continue;
        s += (s.empty() ? "" : "|") + std::string(n.name);
        mask &= ~n.bit;
    }
    if (mask != 0 || s.empty())
        s += (s.empty() ? "" : "|") + hex(mask);
    return s;
}

// NULL is `null`; otherwise quoted, bytes outside printable ASCII escaped,
// as in the module's text dump.
std::string quoted(const program::Name& n) {
    if (!n)
        return "null";
    static constexpr char Digits[] = "0123456789abcdef";
    std::string s = "\"";
    for (const char c : *n) {
        const auto b = static_cast<unsigned char>(c);
        if (b == '"' || b == '\\') {
            s += '\\';
            s += c;
        } else if (b >= 0x20 && b < 0x7F) {
            s += c;
        } else {
            s += "\\x";
            s += Digits[b >> 4];
            s += Digits[b & 0xF];
        }
    }
    return s + "\"";
}

std::string reg(std::uint32_t r) {
    return "r" + std::to_string(r);
}

std::string operands(const Instr& in) {
    const std::string a = std::to_string(in.a);
    switch (OpTexts[static_cast<std::size_t>(in.op)].form) {
    case Form::None:
        return "";
    case Form::Reg:
        return reg(in.r);
    case Form::Beh:
        return "b" + a;
    case Form::BehFlags:
        return "b" + a + "," + bits(in.b, FlagNames);
    case Form::RegBehFlags:
        return reg(in.r) + ",b" + a + "," + bits(in.b, FlagNames);
    case Form::Io:
        return "io" + a;
    case Form::RegIo:
        return reg(in.r) + ",io" + a;
    case Form::LinkBits:
        return "l" + a + "," + bits(in.b, LinkNames);
    case Form::Link:
        return "l" + a;
    case Form::Pos:
        return a;
    case Form::RegPos:
        return reg(in.r) + "," + a;
    case Form::Insert:
        return "b" + a + ",priority " + std::to_string(static_cast<std::int32_t>(in.b));
    case Form::Graph:
        return "b" + a + ",proc " + std::to_string(in.b);
    }
    return "";
}

// By BodyOp, in its order.
constexpr std::array<std::string_view, 11> BodyOpNames = {"begin", "test",  "out",  "opened", "want", "wake",
                                                          "input", "self", "late", "long",   "next"};
static_assert(BodyOpNames.size() == static_cast<std::size_t>(BodyOp::Next) + 1);

std::string body_operands(const BodyInstr& in, const Body& body) {
    const std::string a = std::to_string(in.a);
    const auto child = [&] { return " b" + std::to_string(body.children[in.bit].behavior); };
    switch (in.op) {
    case BodyOp::Begin:
    case BodyOp::Next:
        return "";
    case BodyOp::Test:
        return " io" + a + "," + std::to_string(in.skip);
    case BodyOp::Out:
        return " io" + a + ",arc " + std::to_string(in.arc) + "," + std::to_string(in.skip);
    case BodyOp::Opened:
        return " " + std::to_string(in.bit) + ",arc " + std::to_string(in.arc) + "," + std::to_string(in.skip);
    case BodyOp::Want:
    case BodyOp::Wake:
        return child() + ",io" + a;
    case BodyOp::Input:
        return child();
    case BodyOp::SelfOut:
        return " io" + a;
    case BodyOp::Late:
    case BodyOp::Long:
        return " l" + std::to_string(body.delays[in.a].link);
    }
    return "";
}

std::string line_number(std::size_t pos) {
    const std::string number = std::to_string(pos);
    return std::string(number.size() < 6 ? 6 - number.size() : 0, ' ') + number + "  ";
}

std::string dump(const Body& body) {
    if (body.refusal != Refusal::No)
        return "none: " + std::string(text(body.refusal)) + "\n";
    std::string s = body.flat ? "" : "by priority\n";
    for (std::uint32_t pos = 0; pos < body.code.size(); ++pos) {
        if (body.scan == pos && body.scan != body.begin)
            s += "scan:\n";
        if (body.begin == pos)
            s += "start:\n";
        for (const Body::Child& c : body.children)
            if (c.segment == pos)
                s += (c.kernel ? "after kcall b" : "after b") + std::to_string(c.behavior) + ":\n";
        const BodyInstr& in = body.code[pos];
        s += line_number(pos) + std::string(BodyOpNames[static_cast<std::size_t>(in.op)]) + body_operands(in, body) +
             "\n";
    }
    return s;
}

}  // namespace

std::string dump(const program::Module& m, const own::OwnReading& graph, const Code& code) {
    const Source& source = graph.source;
    const auto io = [](std::uint32_t n) { return n == None ? std::string("none") : "io" + std::to_string(n); };
    std::string s = "code of %" + std::to_string(graph.records.behaviors[0]->id.index) + "\nbehaviors\n";
    for (std::size_t i = 0; i < source.behaviors.size(); ++i) {
        const program::BehaviorId id = graph.records.behaviors[i]->id;
        s += "  b" + std::to_string(i) + " %" + std::to_string(id.index) + " " + quoted(m.behavior(id)->name) +
             " priority " + std::to_string(source.behaviors[i].priority) + "\n";
    }
    s += "ios\n";
    for (std::size_t i = 0; i < source.ios.size(); ++i) {
        const std::uint32_t owner = source.ios[i].owner;
        s += "  io" + std::to_string(i) + (source.ios[i].input ? " in" : " out") + " of " +
             (owner == None ? "none" : "b" + std::to_string(owner)) + "\n";
    }
    s += "links\n";
    for (std::size_t i = 0; i < source.links.size(); ++i)
        s += "  l" + std::to_string(i) + " " + io(source.links[i].start) + " -> " + io(source.links[i].end) + " delay " +
             std::to_string(source.links[i].delay) + "\n";
    if (const Layout layout = outline_of(source).layout; layout.bytes != 0) {
        const auto place = [](const char* what, std::size_t n, std::uint32_t at) {
            return at == None ? std::string()
                              : "  " + (what + std::to_string(n)) + " at " + std::to_string(at) + "\n";
        };
        s += "layout, " + std::to_string(layout.bytes) + " bytes\n";
        for (std::size_t i = 0; i < source.behaviors.size(); ++i)
            s += place("b", i, layout.records[i]);
        for (std::uint32_t i = 0; i < source.ios.size(); ++i)
            s += place("io", i, layout.port(source, i));
        for (std::uint32_t i = 0; i < source.links.size(); ++i)
            s += place("l", i, layout.countdown(source, i));
        for (std::size_t i = 0; i < layout.graphs.size(); ++i)
            s += place("graph ", i, layout.graphs[i]) + place("queue ", i, layout.queues[i]);
    }
    std::size_t next = 0;  // the procedure whose code comes next
    const Procedure* p = nullptr;
    for (std::uint32_t pos = 0; pos < code.code.size(); ++pos) {
        if (next < code.procedures.size() && pos == code.procedures[next].scan) {
            p = &code.procedures[next];
            s += "proc " + std::to_string(next++) + " b" + std::to_string(p->graph) + "\nscan:\n";
        }
        if (p && pos == p->loop)
            s += "loop:\n";
        if (p && pos == p->tail)
            s += "tail:\n";
        if (p)
            for (const Procedure::Sub& sub : p->subs)
                if (sub.pos == pos)
                    s += "at b" + std::to_string(sub.behavior) + ":\n";
        const Instr& in = code.code[pos];
        s += line_number(pos) + std::string(OpTexts[static_cast<std::size_t>(in.op)].name);
        const std::string ops = operands(in);
        s += (ops.empty() ? "" : " ") + ops + "\n";
    }
    for (std::size_t n = 0; n < code.bodies.size(); ++n)
        s += "body of proc " + std::to_string(n) + "\n" + dump(code.bodies[n]);
    return s;
}

}  // namespace reck2::lean
