// reck2-proto-check <trace>: every instance of a compiled building block in an
// oracle trace (docs/spec/oracle-trace.md section 4.3) against a new instance
// the CK layer builds from the block's prototype (docs/impl/n1-handles.md
// H3, H6): Context::create_behavior, then CKBehavior::InitFromPrototype, read
// back from the module.
//
// A B line is matched by its prototype GUID and the declaration's version; a
// line of another version was saved by another version of the block, which
// no compiled prototype builds: it is counted, not compared. What is compared
// (n1-handles.md H6 gives the reasons):
// - the block: name, kind, version (the one InitFromPrototype gave the new
//   instance), behaviour flags without TOPMOST (cleared when the block is put
//   in a graph), compatible class, fn, cb, cbmask, object flags; fn not
//   for a prototype whose row lists the functions its callback may swap in
//   (its load callback decides fn, and the replay compares fn of every
//   structure line after the load, a stronger check; the main session's
//   ruling on H7);
// - each list (in, out, pin, pout, loc): the count, and per item its name,
//   its object flags and, for a parameter, its type;
// - object flags without the bits the creation path or the graph decides
//   (compared_flags).
// Not compared: CK_IDs, owner, parent, target, priority, links, sources,
// destinations (the graph's) and values. The plan's exception, per list: a
// list the prototype's behaviour flags let vary (ListRules) may have another
// count and other parameter types; such an instance counts as exempted, with
// the kinds of its differences. Any other difference counts as different.
//
// Prints the counts per prototype and the first differences, then a RESULT
// line. Exit 0 when at least one instance was compared and none differs, 1
// otherwise, 2 when the file cannot be read or an instance cannot be built.

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "reck2/ck/blocks.hpp"
#include "reck2/ck/context.hpp"
#include "trace_lines.hpp"

namespace {

namespace pg = reck2::program;
using reck2::oracle::split;

std::optional<std::uint32_t> number(std::string_view s, int base) {
    std::uint32_t v = 0;
    if (!(base == 16 ? reck2::oracle::hex(s, v) : reck2::oracle::dec(s, v))) return std::nullopt;
    return v;
}

std::string text(const pg::Name& n) {
    return n ? "\"" + *n + "\"" : "NULL";
}

std::string hex(std::uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof b, "%08x", v);
    return b;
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

// An IO or a parameter: what is compared of it.
struct Item {
    pg::Name name;
    std::uint32_t flags = 0;  // object flags
    pg::Guid type;            // parameters only
};

struct ListRule {
    const char* key;
    CKDWORD varies;  // the prototype's behaviour flags that let this list vary
};

// CKEnums.h: the VARIABLE flags let the editor change a list's count, the
// INTERNALLYCREATED flags let the block's own code create, delete or retype
// its items.
constexpr ListRule ListRules[] = {
    {"in", CKBEHAVIOR_VARIABLEINPUTS | CKBEHAVIOR_INTERNALLYCREATEDINPUTS},
    {"out", CKBEHAVIOR_VARIABLEOUTPUTS | CKBEHAVIOR_INTERNALLYCREATEDOUTPUTS},
    {"pin", CKBEHAVIOR_VARIABLEPARAMETERINPUTS | CKBEHAVIOR_INTERNALLYCREATEDINPUTPARAMS},
    {"pout", CKBEHAVIOR_VARIABLEPARAMETEROUTPUTS | CKBEHAVIOR_INTERNALLYCREATEDOUTPUTPARAMS},
    {"loc", CKBEHAVIOR_INTERNALLYCREATEDLOCALPARAMS},
};
constexpr std::size_t ListCount = std::size(ListRules);

// The object flags a built and a loaded instance can share: without DYNAMIC
// (CKContext::CreateObject's option; a copied or dynamically loaded object
// has it), an input parameter's shared bit (the graph's ShareSourceWith; the
// bit has no meaning on the other kinds, so it is cleared on all) and,
// on an IO or a parameter, NAMESHARED (InitFromPrototype shares every item's
// name; CKBehavior::HierarchyPostLoad shares a loaded item's name only where
// it differed from the prototype's). The block's own name is shared both
// ways, so its NAMESHARED is compared.
std::uint32_t compared_flags(std::uint32_t flags, bool block) {
    std::uint32_t ignore = CK_OBJECT_DYNAMIC | CK_PARAMETERIN_SHARED;
    if (!block) ignore |= CK_OBJECT_NAMESHARED;
    return flags & ~ignore;
}

std::string kernel_text(const pg::Kernel& k) {
    return k.prototype ? "proto" : k.host ? "host" : "none";
}

// The new instance, read back from the module.
struct Instance {
    const reck2::ck::Declared* declared = nullptr;
    pg::Name name;
    std::uint32_t flags = 0;
    std::uint32_t object_flags = 0;
    std::uint32_t compatible_class = 0;
    std::uint32_t version = 0;
    std::string fn, cb;
    std::optional<CKDWORD> callback_mask;
    std::vector<Item> lists[ListCount];
};

std::optional<Instance> build(reck2::ck::Context& context, const reck2::ck::Declared& d) {
    CKBehavior* beh = static_cast<CKBehavior*>(context.CreateObject(CKCID_BEHAVIOR));
    if (!beh || beh->InitFromPrototype(d.prototype.get()) != CK_OK) return std::nullopt;
    const reck2::vm::Vm& vm = context.vm();
    const pg::Module& m = vm.module;
    const pg::Behavior& b = *m.behavior(m.as_behavior(*context.entry_of(*beh)));
    Instance r;
    r.declared = &d;
    r.name = b.name;
    r.flags = b.flags;
    r.object_flags = b.object_flags;
    r.compatible_class = b.compatible_class;
    r.version = m.prototype(b.prototype) ? m.prototype(b.prototype)->version : 0;
    r.fn = kernel_text(b.function);
    r.cb = kernel_text(b.callback);
    r.callback_mask = context.callback_mask(m.prototype(b.binding));
    for (const pg::IoId io : b.inputs) r.lists[0].push_back({m.io(io)->name, m.io(io)->object_flags, {}});
    for (const pg::IoId io : b.outputs) r.lists[1].push_back({m.io(io)->name, m.io(io)->object_flags, {}});
    for (const pg::ParamInId p : b.input_params) {
        const pg::ParamIn& q = *m.param_in(p);
        r.lists[2].push_back({q.name, q.object_flags, vm.types.reported(q.type)});
    }
    for (const pg::ParamId p : b.output_params) {
        const pg::Param& q = *m.param(p);
        r.lists[3].push_back({q.name, q.object_flags, vm.types.reported(q.type)});
    }
    for (const pg::ParamId p : b.local_params) {
        const pg::Param& q = *m.param(p);
        r.lists[4].push_back({q.name, q.object_flags, vm.types.reported(q.type)});
    }
    return r;
}

struct PerPrototype {
    std::uint64_t lines = 0;
    std::uint64_t other_version = 0;
    std::uint64_t same = 0;
    std::uint64_t exempted = 0;
    std::uint64_t different = 0;
    std::uint64_t fn_not_compared = 0;  // lines whose fn the load callback decides
    std::map<std::string, std::uint64_t> exempted_kinds;  // instance lines per kind of exempted difference
};

struct Checker {
    std::vector<Instance> built;
    std::map<std::string, PerPrototype> per;  // by prototype name
    std::set<std::uint32_t> ids;
    std::uint64_t lines = 0;
    std::uint64_t differences = 0;
    std::vector<std::string> first;

    // One instance line against the instance built from its prototype.
    void instance(std::uint64_t at, const Line& b, const std::map<std::string, Line, std::less<>>& block,
                  const Instance& want) {
        PerPrototype& p = per[want.declared->prototype->GetName()];
        ++lines;
        ++p.lines;
        if (const auto id = number(b.field("id"), 10)) ids.insert(*id);
        const auto version = number(b.field("ver"), 16);
        if (version != static_cast<std::uint32_t>(want.declared->declaration->GetVersion())) {
            ++p.other_version;
            return;
        }

        std::vector<std::string> errors;
        std::set<std::string> exempt;
        const auto differ = [&errors](const std::string& what) { errors.push_back(what); };

        if (version != want.version) differ("ver " + std::string(b.field("ver")) + ", built " + hex(want.version));
        pg::Name n;
        if (!reck2::oracle::name(b.field("name"), n) || n != want.name)
            differ("name " + std::string(b.field("name")) + ", built " + text(want.name));
        if (b.field("kind") != "function") differ("kind " + std::string(b.field("kind")));
        const auto flags = number(b.field("flags"), 16);
        const std::uint32_t topmost = CKBEHAVIOR_TOPMOST;
        if (!flags || (*flags & ~topmost) != (want.flags & ~topmost))
            differ("flags " + std::string(b.field("flags")) + ", built " + hex(want.flags));
        const auto oflags = number(b.field("oflags"), 16);
        if (!oflags || compared_flags(*oflags, true) != compared_flags(want.object_flags, true))
            differ("oflags " + std::string(b.field("oflags")) + ", built " + hex(want.object_flags));
        if (number(b.field("cclass"), 10) != want.compatible_class)
            differ("cclass " + std::string(b.field("cclass")));
        if (!want.declared->block->functions.empty())
            ++p.fn_not_compared;
        else if (b.field("fn") != want.fn)
            differ("fn " + std::string(b.field("fn")) + ", built " + want.fn);
        if (b.field("cb") != want.cb) differ("cb " + std::string(b.field("cb")) + ", built " + want.cb);
        if (!want.callback_mask || number(b.field("cbmask"), 16) != *want.callback_mask)
            differ("cbmask " + std::string(b.field("cbmask")));

        const CKDWORD proto_flags = want.declared->prototype->GetBehaviorFlags();
        for (std::size_t l = 0; l < ListCount; ++l) {
            const std::string key = ListRules[l].key;
            const bool varies = (proto_flags & ListRules[l].varies) != 0;
            const std::string_view refs_text = b.field(key);
            const auto refs = refs_text == "-" ? std::vector<std::string_view>() : split(refs_text, ',');
            const std::vector<Item>& items = want.lists[l];
            if (refs.size() != items.size()) {
                if (varies)
                    exempt.insert(key + " count");
                else
                    differ(key + ": " + std::to_string(refs.size()) + " items, built " + std::to_string(items.size()));
            }
            // Items past the built count exist only by the list's variation.
            for (std::size_t i = 0; i < refs.size() && i < items.size(); ++i) {
                const std::string at_item = key + " item " + std::to_string(i);
                const auto it = block.find(refs[i]);
                if (it == block.end()) {
                    differ(at_item + " is not in the block");
                    continue;
                }
                const Line& e = it->second;
                pg::Name en;
                if (!reck2::oracle::name(e.field("name"), en) || en != items[i].name)
                    differ(at_item + " name " + std::string(e.field("name")) + ", built " + text(items[i].name));
                const auto eflags = number(e.field("oflags"), 16);
                if (!eflags || compared_flags(*eflags, false) != compared_flags(items[i].flags, false))
                    differ(at_item + " oflags " + std::string(e.field("oflags")) + ", built " + hex(items[i].flags));
                if (l < 2) continue;  // an IO has no type
                pg::Guid type;
                if (!reck2::oracle::guid(e.field("type"), type)) {
                    differ(at_item + " type unreadable");
                } else if (!(type == items[i].type)) {
                    if (varies)
                        exempt.insert(key + " type");
                    else
                        differ(at_item + " type " + std::string(e.field("type")));
                }
            }
        }

        if (!errors.empty()) {
            ++p.different;
            differences += errors.size();
            for (const std::string& e : errors)
                if (first.size() < 20) first.push_back("line " + std::to_string(at) + " id=" + std::string(b.field("id")) + ": " + e);
        } else if (!exempt.empty()) {
            ++p.exempted;
            for (const std::string& k : exempt) ++p.exempted_kinds[k];
        } else {
            ++p.same;
        }
    }

    const Instance* find(std::string_view proto) const {
        pg::Guid g;
        if (!reck2::oracle::guid(proto, g)) return nullptr;
        for (const Instance& i : built)
            if (i.declared->declaration->GetGuid() == CKGUID(g.d1, g.d2)) return &i;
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

    CKContext* ctx = nullptr;
    if (CKCreateContext(&ctx, nullptr, 0, 0) != CK_OK) return 2;
    reck2::ck::Context& context = reck2::ck::context_of(*ctx);
    Checker c;
    if (context.prototypes().size() != reck2::ck::real_blocks().size()) {
        std::fprintf(stderr, "reck2-proto-check: a compiled block does not declare a prototype\n");
        return 2;
    }
    for (const reck2::ck::Declared& d : context.prototypes()) {
        std::optional<Instance> i = build(context, d);
        if (!i) {
            std::fprintf(stderr, "reck2-proto-check: no instance of %s\n", d.block->source);
            return 2;
        }
        c.built.push_back(std::move(*i));
    }

    // A structure block's lines by #n, and where each B line is, checked at
    // endstruct.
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
                if (const Instance* want = c.find(block[n].field("proto"))) c.instance(at, block[n], block, *want);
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

    std::uint64_t other = 0, same = 0, exempted = 0, different = 0;
    std::printf("compiled prototypes %zu\n", c.built.size());
    std::printf("structure blocks %llu\n", static_cast<unsigned long long>(structure_blocks));
    for (const auto& [n, p] : c.per) {
        std::printf("  \"%s\": %llu instance lines, %llu of another version; %llu same, %llu exempted, %llu different\n",
                    n.c_str(), static_cast<unsigned long long>(p.lines), static_cast<unsigned long long>(p.other_version),
                    static_cast<unsigned long long>(p.same), static_cast<unsigned long long>(p.exempted),
                    static_cast<unsigned long long>(p.different));
        if (p.fn_not_compared)
            std::printf("    not compared: fn (decided by the load callback) on %llu\n",
                        static_cast<unsigned long long>(p.fn_not_compared));
        for (const auto& [k, count] : p.exempted_kinds)
            std::printf("    exempted for %s: %llu\n", k.c_str(), static_cast<unsigned long long>(count));
        other += p.other_version;
        same += p.same;
        exempted += p.exempted;
        different += p.different;
    }
    const std::uint64_t compared = same + exempted + different;
    std::printf("instance lines %llu (distinct CK_IDs %zu), of another version %llu\n",
                static_cast<unsigned long long>(c.lines), c.ids.size(), static_cast<unsigned long long>(other));
    std::printf("compared %llu: same %llu, exempted %llu, different %llu (differences %llu)\n",
                static_cast<unsigned long long>(compared), static_cast<unsigned long long>(same),
                static_cast<unsigned long long>(exempted), static_cast<unsigned long long>(different),
                static_cast<unsigned long long>(c.differences));
    for (const auto& f : c.first) std::printf("  %s\n", f.c_str());
    const char* result = compared == 0 ? "NOTHING-COMPARED" : different ? "DIFFERENT" : "SAME";
    std::printf("RESULT: %s\n", result);
    CKCloseContext(ctx);
    return compared != 0 && different == 0 ? 0 : 1;
}
