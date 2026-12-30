#include "reck2/lean/regions.hpp"

#include <algorithm>
#include <format>
#include <stdexcept>

#include "reck2/lean/kernel_call.hpp"
#include "reck2/lean/region_steps.hpp"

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
    if (regions)
        key.push_back(RECK2_REGION_REVISION);
    return key;
}

namespace {

// Bound both branches and statements per function. The work for each child is a single call,
// independent of the number of its outputs and of the links starting at each output.
struct Printer {
    std::string functions, regions, procedures, outputs, targets;
    std::uint32_t region = 0, output = 0, target = 0;

    void segment(const Body& body, std::uint32_t pc) {
        while (body.code[pc].op != BodyOp::Next) {
            const auto end = body.code[pc].skip;
            const auto first = target;
            for (++pc; pc < end; ++pc) {
                const BodyInstr& i = body.code[pc];
                switch (i.op) {
                case BodyOp::Want:
                    targets += std::format("    {{Target::Want, {}, {}}},\n", i.bit, i.a);
                    break;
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
            outputs += std::format("    {{{}, {}}},\n", first, target);
            ++output;
        }
    }

    void procedure(const Body& body, ChildAt parent) {
        procedures += std::format("    {{{}, {}, {}}},\n", parent.graph, parent.child, region);
        constexpr auto size = native::regions::RegionSize;
        for (std::size_t base = 0; base < body.children.size(); base += size) {
            functions += std::format("void region_{}(Step& step) {{\n    constexpr Index RegionNumber = {};\n", region, base / size);
            regions += std::format("    region_{},\n", region++);
            std::string cases;
            for (auto n = base; n < std::min(body.children.size(), base + size); ++n) {
                const Body::Child& c = body.children[n];
                functions += std::format("    static constexpr Child Child_{}{{{}, {}, {}}};\n", n, n, c.behavior, output);
                cases += std::format("        case Child_{}.ordinal: step.", n);
                if (c.procedure != None) {
                    functions += std::format("    constexpr Index Graph_{} = {};\n", c.procedure, c.procedure);
                    cases += std::format("subgraph(Child_{}, Graph_{}); break;\n", n, c.procedure);
                } else {
                    cases += std::format("{}(Child_{}); break;\n", c.kernel ? "kernel" : "call", n);
                }
                segment(body, c.segment);
            }
            functions += "    do {\n        switch (step.child) {\n" + cases +
                         "        }\n    } while (step.advance(RegionNumber));\n}\n";
        }
    }
};

}  // namespace

std::string print_regions(const Compiled& script, const Placement& placement) {
    if (!can_print_regions(script))
        return {};
    const Code& code = script.code();
    Printer printer;
    for (std::uint32_t p = 0; p < code.bodies.size(); ++p)
        printer.procedure(code.bodies[p], code.parent[code.procedures[p].graph]);

    std::string out = "// Printed by reCK2. One call per child, in bounded regions.\n"
                      "#include \"reck2/lean/region_steps.hpp\"\n"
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
           "}\nvoid prepare() {}\nconstexpr Index Key[] = {";
    const auto key = library_key(script, placement, true);
    for (std::size_t i = 0; i < key.size(); ++i)
        out += std::format("{}{},", i % 24 == 0 ? "\n" : "", key[i]);
    const auto symbol = code_symbol(key_digits(key));
    return out + std::format("\n}};\n}}\nextern const reck2::lean::native::Code {} = {{Key, run, prepare}};\n", symbol);
}

}  // namespace reck2::lean
