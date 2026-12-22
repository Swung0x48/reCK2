#include "reck2/lean/text.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "reck2/program/flags.hpp"
#include "reck2/state/store.hpp"

namespace reck2::lean {

namespace {

namespace bf = program::behavior_flags;
namespace lf = state::link_old_flags;

// Which operands an instruction prints, in order.
enum class Form : std::uint8_t {
    None, Reg, Beh, BehFlags, RegBehFlags, Io, RegIo, LinkBits, Link, Pos, RegPos,
    BehFlagsIs, IoIs, LinkIs, Value,
};

struct OpText {
    std::string_view name;
    Form form;
};

// By Op, in its order.
constexpr std::array<OpText, 29> OpTexts = {{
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
    {"insert", Form::Beh},
    {"pop", Form::Pos},
    {"br", Form::Pos},
    {"brt", Form::RegPos},
    {"brf", Form::RegPos},
    {"call", Form::Beh},
    {"ret", Form::None},
    {"gflags", Form::BehFlagsIs},
    {"gio", Form::IoIs},
    {"glink", Form::LinkIs},
    {"glist", Form::Pos},
    {"glimit", Form::Value},
    {"onfail", Form::Pos},
    {"spop", Form::None},
    {"exit", Form::Pos},
    {"put", Form::Pos},
}};
static_assert(OpTexts.size() == static_cast<std::size_t>(Op::Put) + 1);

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
    case Form::BehFlagsIs:
        return "b" + a + "," + bits(in.b, FlagNames) + "=" + hex(in.r);
    case Form::IoIs:
        return "io" + a + "=" + std::to_string(in.r);
    case Form::LinkIs:
        return "l" + a + "=" + std::to_string(in.r & 0xFFFF) + ((in.r & 0x10000) != 0 ? ",queued" : "");
    case Form::Value:
        return std::to_string(in.r);
    }
    return "";
}

}  // namespace

std::string dump(const program::Module& m, const Unit& u) {
    std::string s = "unit %" + std::to_string(u.root.index) + " version " + std::to_string(u.version) + "\n";
    s += "behaviors\n";
    for (std::size_t i = 0; i < u.behaviors.size(); ++i) {
        const program::Behavior* b = m.behavior(u.behaviors[i].id);
        s += "  b" + std::to_string(i) + " %" + std::to_string(u.behaviors[i].id.index) + " " +
             (b ? quoted(b->name) : "stale") + " priority " + std::to_string(u.behaviors[i].priority) + "\n";
    }
    s += "ios\n";
    for (std::size_t i = 0; i < u.ios.size(); ++i) {
        const program::Io* io = m.io(u.ios[i].id);
        s += "  io" + std::to_string(i) + " %" + std::to_string(u.ios[i].id.index) + " " +
             (io ? quoted(io->name) + " of %" + std::to_string(io->owner.index) : "stale") + "\n";
    }
    s += "links\n";
    for (std::size_t i = 0; i < u.links.size(); ++i)
        s += "  l" + std::to_string(i) + " %" + std::to_string(u.links[i].id.index) + " delay " +
             std::to_string(u.links[i].initial_delay) + "\n";
    for (const Procedure& p : u.procedures) {
        s += "proc b" + std::to_string(p.graph) + " registers " + std::to_string(p.registers) + (p.closed ? " closed" : "") +
             "\n";
        const std::uint32_t end = &p == &u.procedures.back() ? static_cast<std::uint32_t>(u.code.size())
                                                              : (&p + 1)->scan;
        for (std::uint32_t pos = p.scan; pos < end; ++pos) {
            if (pos == p.scan)
                s += "scan:\n";
            if (pos == p.tail)
                s += "tail:\n";
            for (const SubLabel& sub : p.subs)
                if (sub.pos == pos)
                    s += "at b" + std::to_string(sub.row) + (sub.local ? " local" : "") + ":\n";
            const Instr& in = u.code[pos];
            const std::string number = std::to_string(pos);
            s += std::string(number.size() < 6 ? 6 - number.size() : 0, ' ') + number + "  " +
                 std::string(OpTexts[static_cast<std::size_t>(in.op)].name);
            const std::string ops = operands(in);
            s += (ops.empty() ? "" : " ") + ops + "\n";
        }
    }
    return s;
}

}  // namespace reck2::lean
