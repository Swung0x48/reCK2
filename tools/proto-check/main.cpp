// reck2-proto-check <trace>: every instance of a compiled building block in an
// oracle trace (docs/spec/oracle-trace.md section 4.3) against what the
// block's unchanged source declares (docs/impl/n1-handles.md H3). For each B
// line whose prototype GUID is a RealBlocks row: the name, version and
// compatible class, and the inputs, outputs, input, output and local
// parameters, each list's count and every item's name (parameters: and type),
// against the declaration and the prototype its creation function builds.
//
// Prints the counts and the first differences, then a RESULT line. Exit 0 when
// at least one instance was compared and none differs, 1 otherwise, 2 when the
// file cannot be read or a block cannot be declared.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "reck2/ck/blocks.hpp"

namespace {

std::vector<std::string_view> split(std::string_view s, char sep) {
    std::vector<std::string_view> out;
    std::size_t start = 0;
    for (;;) {
        const std::size_t at = s.find(sep, start);
        out.push_back(s.substr(start, at == std::string_view::npos ? std::string_view::npos : at - start));
        if (at == std::string_view::npos) return out;
        start = at + 1;
    }
}

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::optional<std::uint32_t> number(std::string_view s, int base) {
    if (s.empty() || s.size() > 10) return std::nullopt;
    std::uint64_t v = 0;
    for (const char c : s) {
        const int d = hex_digit(c);
        if (d < 0 || d >= base) return std::nullopt;
        v = v * static_cast<std::uint64_t>(base) + static_cast<std::uint64_t>(d);
    }
    if (v > 0xFFFFFFFFu) return std::nullopt;
    return static_cast<std::uint32_t>(v);
}

// A name field (section 2): "-" is NULL, else quoted with %XX escapes.
// std::nullopt inside: NULL. Outer std::nullopt: malformed.
std::optional<std::optional<std::string>> name(std::string_view s) {
    if (s == "-") return std::optional<std::string>();
    if (s.size() < 2 || s.front() != '"' || s.back() != '"') return std::nullopt;
    std::string out;
    for (std::size_t i = 1; i + 1 < s.size(); ++i) {
        if (s[i] != '%') {
            out.push_back(s[i]);
            continue;
        }
        if (i + 2 >= s.size() - 1 || hex_digit(s[i + 1]) < 0 || hex_digit(s[i + 2]) < 0) return std::nullopt;
        out.push_back(static_cast<char>(hex_digit(s[i + 1]) * 16 + hex_digit(s[i + 2])));
        i += 2;
    }
    return std::optional<std::string>(out);
}

std::optional<CKGUID> guid(std::string_view s) {
    const auto parts = split(s, ':');
    if (parts.size() != 2) return std::nullopt;
    const auto d1 = number(parts[0], 16);
    const auto d2 = number(parts[1], 16);
    if (!d1 || !d2) return std::nullopt;
    return CKGUID(*d1, *d2);
}

std::string text(const std::optional<std::string>& n) {
    return n ? "\"" + *n + "\"" : "NULL";
}

// One line of a structure block: its tag and its key=value fields.
struct Line {
    std::string tag;
    std::map<std::string, std::string, std::less<>> fields;

    std::string_view field(std::string_view key) const {
        const auto it = fields.find(key);
        return it == fields.end() ? std::string_view() : std::string_view(it->second);
    }
};

struct Checker {
    std::vector<reck2::ck::Declared> declared;
    std::uint64_t instances = 0;
    std::uint64_t differing = 0;
    std::uint64_t difference_count = 0;
    std::set<std::uint32_t> ids;
    std::map<std::string, std::uint64_t> per_block;  // instances per prototype name
    std::vector<std::string> first;

    void differ(std::uint64_t line, std::string_view id, const std::string& what) {
        ++difference_count;
        if (first.size() < 20) first.push_back("line " + std::to_string(line) + " id=" + std::string(id) + ": " + what);
    }

    // `kind`: "in" ... "loc"; `names` / `types` per item of the prototype's list
    // (types empty for IOs).
    void list(std::uint64_t at, const Line& b, const std::map<std::string, Line, std::less<>>& block,
              std::string_view kind, const std::vector<const char*>& names, const std::vector<CKGUID>& types,
              bool& same) {
        const std::string_view ids_text = b.field(kind);
        const auto refs = ids_text == "-" ? std::vector<std::string_view>() : split(ids_text, ',');
        if (refs.size() != names.size()) {
            same = false;
            differ(at, b.field("id"), std::string(kind) + ": " + std::to_string(refs.size()) + " items, declared " +
                                          std::to_string(names.size()));
            return;
        }
        for (std::size_t i = 0; i < refs.size(); ++i) {
            const auto it = block.find(refs[i]);
            if (it == block.end()) {
                same = false;
                differ(at, b.field("id"), std::string(kind) + " item " + std::to_string(i) + " is not in the block");
                continue;
            }
            const auto n = name(it->second.field("name"));
            const std::optional<std::string> want = names[i] ? std::optional<std::string>(names[i]) : std::nullopt;
            if (!n || *n != want) {
                same = false;
                differ(at, b.field("id"), std::string(kind) + " item " + std::to_string(i) + " name " +
                                              (n ? text(*n) : "unreadable") + ", declared " + text(want));
            }
            if (types.empty()) continue;
            const auto g = guid(it->second.field("type"));
            if (!g || *g != types[i]) {
                same = false;
                differ(at, b.field("id"), std::string(kind) + " item " + std::to_string(i) + " type " +
                                              std::string(it->second.field("type")) + " differs from the declaration");
            }
        }
    }

    void instance(std::uint64_t at, const Line& b, const std::map<std::string, Line, std::less<>>& block,
                  const reck2::ck::Declared& d) {
        CKObjectDeclaration& od = *d.declaration;
        CKBehaviorPrototype& p = *d.prototype;
        ++instances;
        ++per_block[p.GetName()];
        if (const auto id = number(b.field("id"), 10)) ids.insert(*id);
        bool same = true;

        const auto n = name(b.field("name"));
        if (!n || *n != std::optional<std::string>(p.GetName())) {
            same = false;
            differ(at, b.field("id"), "name " + (n ? text(*n) : "unreadable") + ", declared \"" + p.GetName() + "\"");
        }
        if (number(b.field("ver"), 16) != od.GetVersion()) {
            same = false;
            differ(at, b.field("id"), "version " + std::string(b.field("ver")) + " differs from the declaration");
        }
        if (number(b.field("cclass"), 10) != static_cast<std::uint32_t>(od.GetCompatibleClassId())) {
            same = false;
            differ(at, b.field("id"), "compatible class " + std::string(b.field("cclass")) +
                                          " differs from the declaration");
        }

        const auto names = [](auto** l, int count) {
            std::vector<const char*> out;
            for (int i = 0; i < count; ++i) out.push_back(l[i]->Name);
            return out;
        };
        const auto param_types = [](CKPARAMETER_DESC** l, int count) {
            std::vector<CKGUID> out;
            for (int i = 0; i < count; ++i) out.push_back(l[i]->Guid);
            return out;
        };
        list(at, b, block, "in", names(p.GetInIOList(), p.GetInputCount()), {}, same);
        list(at, b, block, "out", names(p.GetOutIOList(), p.GetOutputCount()), {}, same);
        list(at, b, block, "pin", names(p.GetInParameterList(), p.GetInParameterCount()),
             param_types(p.GetInParameterList(), p.GetInParameterCount()), same);
        list(at, b, block, "pout", names(p.GetOutParameterList(), p.GetOutParameterCount()),
             param_types(p.GetOutParameterList(), p.GetOutParameterCount()), same);
        list(at, b, block, "loc", names(p.GetLocalParameterList(), p.GetLocalParameterCount()),
             param_types(p.GetLocalParameterList(), p.GetLocalParameterCount()), same);
        if (!same) ++differing;
    }

    const reck2::ck::Declared* find(std::string_view proto) const {
        const auto g = guid(proto);
        if (!g) return nullptr;
        for (const auto& d : declared)
            if (d.declaration->GetGuid() == *g) return &d;
        return nullptr;
    }
};

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: reck2-proto-check <trace>\n");
        return 2;
    }
    std::ifstream in(argv[1], std::ios::binary);
    if (!in) {
        std::fprintf(stderr, "reck2-proto-check: cannot open %s\n", argv[1]);
        return 2;
    }

    Checker c;
    for (const reck2::ck::RealBlock& rb : reck2::ck::real_blocks()) {
        auto d = reck2::ck::declare(rb);
        if (!d) {
            std::fprintf(stderr, "reck2-proto-check: %s does not declare a prototype\n", rb.source);
            return 2;
        }
        c.declared.push_back(std::move(*d));
    }

    // A structure block's lines by #n, and where each B line of a compiled
    // prototype is, checked at endstruct.
    std::map<std::string, Line, std::less<>> block;
    std::vector<std::pair<std::uint64_t, std::string>> blocks_found;  // line number, #n
    bool in_struct = false;
    std::uint64_t line_no = 0;
    std::uint64_t structure_blocks = 0;
    std::string raw;
    while (std::getline(in, raw)) {
        ++line_no;
        if (!raw.empty() && raw.back() == '\r') raw.pop_back();
        const auto parts = split(raw, '\t');
        if (parts[0] == "struct") {
            in_struct = true;
            block.clear();
            blocks_found.clear();
            continue;
        }
        if (!in_struct) continue;
        if (parts[0] == "endstruct") {
            in_struct = false;
            ++structure_blocks;
            for (const auto& [at, n] : blocks_found)
                if (const reck2::ck::Declared* d = c.find(block[n].field("proto"))) c.instance(at, block[n], block, *d);
            continue;
        }
        if (parts.size() < 2) continue;
        Line l;
        l.tag = std::string(parts[0]);
        for (std::size_t i = 2; i < parts.size(); ++i) {
            const std::size_t eq = parts[i].find('=');
            if (eq != std::string_view::npos)
                l.fields.emplace(std::string(parts[i].substr(0, eq)), std::string(parts[i].substr(eq + 1)));
        }
        if (l.tag == "B") blocks_found.emplace_back(line_no, std::string(parts[1]));
        block.emplace(std::string(parts[1]), std::move(l));
    }

    std::printf("compiled prototypes %zu\n", c.declared.size());
    std::printf("structure blocks %llu\n", static_cast<unsigned long long>(structure_blocks));
    for (const auto& [n, count] : c.per_block)
        std::printf("  \"%s\": %llu instance lines\n", n.c_str(), static_cast<unsigned long long>(count));
    std::printf("instance lines %llu (distinct CK_IDs %zu)\n", static_cast<unsigned long long>(c.instances),
                c.ids.size());
    std::printf("instance lines with differences %llu (differences %llu)\n",
                static_cast<unsigned long long>(c.differing), static_cast<unsigned long long>(c.difference_count));
    for (const auto& f : c.first) std::printf("  %s\n", f.c_str());
    const char* result = c.instances == 0 ? "NOTHING-COMPARED" : c.differing ? "DIFFERENT" : "SAME";
    std::printf("RESULT: %s\n", result);
    return c.instances != 0 && c.differing == 0 ? 0 : 1;
}
