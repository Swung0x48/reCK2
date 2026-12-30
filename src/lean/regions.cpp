#include "reck2/lean/regions.hpp"

#include <algorithm>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>

#include "reck2/lean/kernel_call.hpp"
#include "reck2/lean/region_steps.hpp"
#include "site_text.hpp"
#include "steps.hpp"
#include "words.hpp"

namespace reck2::lean {

bool needs_regions(const Compiled& script) {
    const Source& s = script.source;
    if (s.options.wide)
        return true;
    // A compact library hit must not construct the interpreter. Count only where a limit could be
    // reached. In particular a link with a delay is not necessarily fired by any arc.
    constexpr auto width = own::ChildMasks::Children;
    for (const auto& b : s.behaviors)
        if (b.children.size() > width ||
            (&b != &s.behaviors.front() && (b.outputs.size() > KernelOutputs || b.shape.outputs > KernelOutputs)))
            return true;
    if (s.ios.size() <= UINT16_MAX &&
        (s.links.size() <= width || std::ranges::count_if(s.links, [](const auto& l) { return l.delay != 0; }) <= width))
        return false;
    return std::ranges::any_of(script.code().bodies, [](const Body& b) { return !b.compact(); });
}

bool can_print_regions(const Compiled& script) {
    const auto& bodies = script.code().bodies;
    return script.outline.layout.bytes && !bodies.empty() &&
           std::ranges::all_of(bodies, [](const Body& b) { return b.refusal == Refusal::No; });
}

std::vector<std::uint32_t> library_key(const Compiled& script, const Placement& placement, bool regions) {
    auto key = key_of(script, placement);
    if (regions) {
        key.push_back(RECK2_REGION_REVISION);
        // Direct port access is only valid for lists without an index.
        for (const auto& b : script.source.behaviors) {
            key.push_back(b.shape.inputs);
            key.push_back(b.shape.outputs);
        }
    }
    return key;
}

namespace {

// Bound both branches and statements per function. The work for each child is a single call,
// independent of the number of its outputs and of the links starting at each output.
struct Printer {
    const Source& source;
    const Placement& placement;
    std::string functions, regions, procedures, outputs, targets;
    std::uint32_t region = 0, output = 0, target = 0;

    std::set<std::string> headers;
    std::map<std::vector<std::uint32_t>, std::string> forms;
    std::vector<std::uint32_t> inputs;
    std::string sites, fill;

    explicit Printer(const Compiled& script, const Placement& at)
        : source(script.source), placement(at), inputs(source.behaviors.size()) {}

    // The frame selects a slice of parameter addresses. Keep aliases and gaps within it.
    static std::uint32_t rebase(SiteShape& shape, const BlockRow& row) {
        std::uint32_t first = None;
        const auto each = [&](auto f) {
            const auto place = [&](Place& p) {
                if (p.where == Place::Where::Ref)
                    f(p.at);
            };
            for (auto* list : {&shape.in, &shape.out, &shape.local})
                for (auto& op : *list) {
                    place(op.place);
                    for (auto& copy : op.copies)
                        place(copy);
                }
            place(shape.target);
            if (row.site.manager != program::Guid{})
                f(shape.manager);
        };
        each([&](auto at) { first = std::min(first, at); });
        each([&](auto& at) { at -= first; });
        return first == None ? 0 : first;
    }

    // Compile each distinct shape once. Input offsets are relative to the current block.
    std::string site(std::uint32_t b, SiteShape shape, std::uint32_t& refs) {
        const auto& function = source.behaviors[b].function;
        const BlockRow& row = *site_row(function);
        refs = rebase(shape, row);
        if (!shape.ports.empty()) {
            inputs[b] = shape.ports.front();
            for (auto& port : shape.ports)
                port -= inputs[b];
        }
        Words key;
        key.put(function.prototype);
        key.put(function.version);
        key.put(std::string_view(function.name));
        key.put(shape);
        auto [at, added] = forms.try_emplace(std::move(key.words));
        if (added) {
            auto& name = at->second;
            name = std::format("Site_{}", forms.size());
            headers.emplace(row.kernel);
            sites += "namespace " + name + " {\n";
            for (std::size_t i = 0; i < shape.ports.size(); ++i)
                sites += std::format("constexpr Input In_{}{{{}}};\n", i, shape.ports[i]);
            const auto value = [](const std::string&, const Place& p) {
                return std::optional(std::pair(std::to_string(p.at), std::to_string(p.size)));
            };
            sites += "}\n" + SiteText{name, function.name, value}.of(row, shape);
            if (row.site.fill)
                fill += std::format("    RECK2_FILL({}, {})\n", name, row.site.fill);
        }
        return at->second;
    }

    std::string includes() const {
        if (forms.empty())
            return {};
        std::string text = "#include \"reck2/blocks/module.hpp\"\n";
        for (const auto& h : headers)
            text += std::format("#include \"headers/{}\"\n", h);
        text += "#include \"reck2/blocks/site_view.hpp\"\nnamespace {\nusing namespace reck2::lean::native;\n"
                "constexpr std::uint32_t InputBase[] = {";
        for (std::size_t i = 0; i < inputs.size(); ++i)
            text += std::format("{}{},", i % 24 == 0 ? "\n" : "", inputs[i]);
        return text + "\n};\nstruct Input { std::uint32_t offset; };\nusing reck2::lean::native::at;\n"
                      "template<class T> RECK2_INLINE T& at(State s, Input i) {\n"
                      "    return at<T>(s, InputBase[at<Header>(s, HeaderAt).at] + i.offset);\n}\n" + sites + "}\n";
    }

    void segment(const Body& body, std::uint32_t pc) {
        while (body.code[pc].op != BodyOp::Next) {
            const auto port = placement.port(body.code[pc].a);
            const auto end = body.code[pc].skip;
            const auto first = target;
            for (++pc; pc < end; ++pc) {
                const BodyInstr& i = body.code[pc];
                switch (i.op) {
                case BodyOp::Want: {
                    const auto& shape = source.behaviors[body.children[i.bit].behavior].shape;
                    const auto offset = shape.inputs <= own::SparseSet::Width ? placement.port(i.a) : None;
                    targets += std::format("    {{Target::Want, {}, {}, {}}},\n", i.bit, i.a, offset);
                    break;
                }
                case BodyOp::SelfOut:
                    targets += std::format("    {{Target::Self, {}, 0}},\n", i.a);
                    break;
                case BodyOp::Late:
                case BodyOp::Long:
                    targets += std::format("    {{Target::Delay, {}, 0}},\n", body.delays[i.a].link);
                    break;
                case BodyOp::Input:
                    continue;  // the indexed entry sees the port itself
                default:
                    throw std::logic_error("unexpected instruction after a child");
                }
                ++target;
            }
            outputs += std::format("    {{{}, {}, {}}},\n", first, target, port);
            ++output;
        }
    }

    void procedure(const Body& body, ChildAt parent, std::uint32_t masks) {
        procedures += std::format("    {{{}, {}, {}, {}}},\n", parent.graph, parent.child, region, masks);
        constexpr auto size = native::regions::RegionSize;
        for (std::size_t base = 0; base < body.children.size(); base += size) {
            functions += std::format("void region_{}(Step& step) {{\n    constexpr Index RegionNumber = {};\n", region, base / size);
            regions += std::format("    region_{},\n", region++);
            // Branch on the kind of call. Identical cases share one copy of the code in this region.
            std::map<std::string, std::string> cases;
            std::string rows;
            for (auto n = base; n < std::min(body.children.size(), base + size); ++n) {
                const Body::Child& c = body.children[n];
                std::string kind;
                std::uint32_t binding = 0;
                if (c.procedure != None) {
                    kind = "Subgraph";
                    binding = c.procedure;
                    cases[kind] = "subgraph(c, c.binding)";
                } else if (const auto* shape = site_of(source, placement, c.behavior)) {
                    kind = site(c.behavior, *shape, binding);
                    cases[kind] = "site<" + kind + "::site>(c, active)";
                } else {
                    kind = c.kernel ? "Kernel" : "Call";
                    cases[kind] = c.kernel ? "kernel(c, active)" : "call(c, active)";
                }
                const auto& block = source.behaviors[c.behavior];
                const auto count = block.shape.outputs > KernelOutputs ||
                                   std::ranges::any_of(block.outputs, [&](auto io) { return placement.port(io) == None; })
                                       ? None : static_cast<std::uint32_t>(block.outputs.size());
                rows += std::format("        {{Kind::{}, {{{}, {}, {}, {}}}}},\n", kind, c.behavior, output, binding, count);
                segment(body, c.segment);
            }
            std::string names, calls;
            for (const auto& [kind, call] : cases) {
                names += kind + ", ";
                calls += std::format("        case Kind::{}: step.{}; break;\n", kind, call);
            }
            functions += "    enum class Kind : Index { " + names + "};\n"
                         "    struct Entry { Kind kind; Child child; };\n"
                         "    static constexpr Entry Children[] = {\n" + rows + "    };\n"
                         "    [[maybe_unused]] std::uint64_t active{};\n"
                         "    do {\n"
                         "        const auto& [kind, c] = Children[step.child % RegionSize];\n"
                         "        switch (kind) {\n" + calls +
                         "        }\n    } while (step.advance(RegionNumber));\n}\n";
        }
    }
};

}  // namespace

std::string print_regions(const Compiled& script, const Placement& placement) {
    if (!can_print_regions(script))
        return {};
    const Code& code = script.code();
    Printer printer(script, placement);
    for (std::uint32_t p = 0; p < code.bodies.size(); ++p)
        printer.procedure(code.bodies[p], code.parent[code.procedures[p].graph], placement.graph(p));

    std::string out = "// Printed by reCK2. One call per child, in bounded regions.\n"
                      + printer.includes() + "#include \"reck2/lean/region_steps.hpp\"\n"
                      "namespace {\nusing namespace reck2::lean::native::regions;\n";
    out += printer.functions;
    const auto table = [&](const char* type, const char* name, const std::string& entries) {
        out += std::format("constexpr {} {}[] = {{\n{}}};\n", type, name, entries.empty() ? "    {},\n" : entries);
    };
    table("Region", "Regions", printer.regions);
    table("Procedure", "Procedures", printer.procedures);
    table("Output", "Outputs", printer.outputs);
    table("Target", "Targets", printer.targets);
    out += "bool run(const reck2::lean::native::Frame& frame) {\n"
           "    return execute(frame, Procedures, Regions, Outputs, Targets);\n"
           "}\nvoid prepare() {\n" + printer.fill + "}\nconstexpr Index Key[] = {";
    const auto key = library_key(script, placement, true);
    for (std::size_t i = 0; i < key.size(); ++i)
        out += std::format("{}{},", i % 24 == 0 ? "\n" : "", key[i]);
    const auto symbol = code_symbol(key_digits(key));
    return out + std::format("\n}};\n}}\nextern const reck2::lean::native::Code {} = {{Key, run, prepare}};\n", symbol);
}

}  // namespace reck2::lean
