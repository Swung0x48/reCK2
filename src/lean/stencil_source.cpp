#include <algorithm>
#include <charconv>
#include <format>
#include <set>

#include "reck2/lean/block_table.hpp"
#include "reck2/lean/stencils.hpp"
#include "site_text.hpp"
#include "stencil_numbers.hpp"
#include "steps.hpp"
#include "words.hpp"

namespace reck2::lean {

namespace {

using By = ChildCall::By;

// The words of a form, read back in the order they were put in.
class Reader {
    // How many of something follow, at most as many as there are words; and those.
    std::size_t count() {
        const std::size_t n = number();
        good_ = good_ && n <= words_.size() - at_;
        return good_ ? n : 0;
    }
    template <typename F>
    auto list(const F& one) {
        std::vector<decltype(one())> out;
        for (std::size_t n = count(); n > 0; --n)
            out.push_back(one());
        return out;
    }

public:
    explicit Reader(std::span<const std::uint32_t> words) : words_(words) {}

    bool all_read() const { return good_ && at_ == words_.size(); }
    std::uint32_t number() {
        if (at_ < words_.size())
            return words_[at_++];
        good_ = false;
        return 0;
    }
    std::string text() {
        std::string out(count(), '\0');
        for (char& c : out)
            c = static_cast<char>(number());
        return out;
    }
    program::Guid guid() {
        const std::uint32_t d1 = number();
        return {d1, number()};
    }
    Place place() {
        Place p;
        p.where = static_cast<Place::Where>(number());
        p.at = number();
        p.size = number();
        return p;
    }
    SiteShape::Operand operand() {
        SiteShape::Operand o;
        o.place = place();
        o.type = guid();
        o.object_class = number();
        o.from_float = number() != 0;
        o.copies = list([this] { return place(); });
        return o;
    }
    SiteShape shape() {
        SiteShape s;
        const auto operands = [this] { return list([this] { return operand(); }); };
        s.in = operands();
        s.out = operands();
        s.local = operands();
        s.ports = list([this] { return number(); });
        s.target = place();
        s.target_class = number();
        s.manager = number();
        if (const std::string name = text(); !name.empty()) {
            const auto rows = operation_table();
            const auto row = std::ranges::find(rows, name, [](const OperationRow& o) { return std::string_view(o.function); });
            good_ = good_ && row != rows.end();
            s.operation = row == rows.end() ? nullptr : &*row;
        }
        s.swapped = number() != 0;
        return s;
    }

private:
    std::span<const std::uint32_t> words_;
    std::size_t at_ = 0;
    bool good_ = true;
};

std::string hole(std::size_t n) { return std::format("V{}", n); }
std::string bit_hole(std::size_t n) { return std::format("B{}", n); }
std::string large_name(std::string_view name, bool large) { return std::format("{}{}", large ? "large_" : "", name); }

std::string stencil(const std::string& name, const std::string& body, const char* begin = "RECK2_STENCIL_BEGIN") {
    return std::format("RECK2_STENCIL({}) {{\n{}\n{}\n}}\n", name, begin, body);
}
const std::string Next = "RECK2_GO(reck2_next);";
const std::string Other = "RECK2_GO(reck2_other);";

// One that runs a child.
std::string child_stencil(const std::string& name, const ChildCall& call, const std::string& constants) {
    const bool hands_over = call.by == By::Site || call.by == By::Kernel;
    return stencil(name, child_text(call, constants) + (hands_over ? "\nRECK2_CHILD_OPENED\n" : "\n") + Next, "RECK2_CHILD_BEGIN");
}

// `large`: for a graph with more bits than a register has.
std::string step_stencil(Step step, bool large = false) {
    const StepRow& row = step_table()[static_cast<std::size_t>(step)];
    std::vector<std::string> holes;
    for (std::size_t i = 0; i < row.args.size(); ++i)
        holes.push_back(!Arg::is_bit(row.args[i]) ? hole(i) : large ? std::format("L{}", i) : bit_hole(i));
    std::string text = filled(row.text, holes);
    const bool waits = text.find("waits") != std::string::npos;  // a variable of the graph's end, when `opened` is no longer used
    if (is_condition(step))
        text = std::format("const bool yes = {};{}\nif (yes)\n    {}\n{}", text, waits ? "\nopened = waits;" : "", Next, Other);
    else if (!is_last(step))
        text += (waits ? "\nopened = waits;\n" : "\n") + Next;
    return stencil(large_name(row.name, large), (waits ? "std::uint32_t waits = static_cast<std::uint32_t>(opened);\n" : "") + text);
}

std::string begin_stencil(bool large = false) {
    return stencil(large_name("begin", large), "{  // the text's variables in the place of what came in the registers\n" +
                                                   std::string(BeginText) + "\nRECK2_BEGUN\n" + Next + "\n}");
}
std::string next_stencil(bool large = false) {
    return stencil(large_name("next", large),
                   filled(NextText, {Other, large ? "std::uint64_t" : "Mask"}) + "\nRECK2_GO(reinterpret_cast<const Stencil*>(reck2_children)[child]);");
}

// The constants a child's text names, for the stencil of its call.
std::string child_constants() {
    return constant("Hole", "Number", hole(0)) + constant("Hole", "Child", hole(1)) + constant("BitHole", "Bit", bit_hole(2));
}

std::string site_stencil(const SiteForm& form, std::size_t number, bool indexed = false) {
    const BlockRow& row = *site_row(form.function);
    const std::string name = std::format("Site_{}", number);
    const ChildCall call{By::Site, row.site.at_rest, form.asked, form.shape.ports.size(), form.outputs};
    std::string out = std::format("namespace {{\nnamespace {} {{  // {}\n{}", name, form.name(), child_constants());
    std::uint32_t last = SiteForm::FirstPlace;
    for (std::size_t i = 0; i < form.shape.ports.size(); ++i) {
        out += constant("Hole", std::format("In_{}", i), hole(form.shape.ports[i]));
        last = std::max(last, form.shape.ports[i] + 1);
    }
    for (std::uint32_t i = 0; i < form.outputs; ++i) {
        out += constant("Hole", std::format("Out_{}", i), hole(last + i));
        out += constant("std::uint64_t", std::format("Opened_{}", i), std::format("std::uint64_t{{1}} << {}", i));
    }
    const auto places = [](const std::string&, const Place& place) {
        return std::optional(std::pair(hole(place.at), std::to_string(place.size)));
    };
    out += "}\n" + SiteText{name, form.function.name, places, true}.of(row, form.shape) + "}\n";
    if (indexed) {
        // The same port, parameter and copy holes as the compact site. V1 selects a descriptor,
        // never a bit. The indexed scheduler owns all fan-out and every continuation.
        return out + stencil(std::format("site_{}", number),
            "h.at = V0;\nh.opened = 0;\n"
            "step.again = " + name + "::site(f, V0, step.opened);\n"
            "if (h.changed) step.opened = h.opened;\n"
            "else step.finish(run.children[V1], run.active, true);\n" + Next, "INDEXED_BEGIN");
    }
    return out + child_stencil(std::format("site_{}", number), call, name);
}

}  // namespace

std::vector<std::uint32_t> SiteForm::words() const {
    Words out;
    out.put(function.prototype);
    out.put(function.version);
    out.put(std::string_view(function.name));
    out.put(asked ? 1u : 0u);
    out.put(outputs);
    out.put(shape);
    return std::move(out.words);
}

std::string SiteForm::name() const {
    const BlockRow* const row = block_row(function.prototype, function.version);
    return (row ? row->name : "?") + (function.name.empty() ? "" : " by " + function.name);
}

SiteForm site_form(const Source& source, const Body::Child& child, std::uint32_t number, const SiteShape& shape, std::vector<std::int32_t>& values) {
    const Source::Behavior& block = source.behaviors[child.behavior];
    const ChildCall call = call_of(source, child, &shape);
    SiteForm form{block.function, call.asked, static_cast<std::uint32_t>(call.outputs), shape};
    values = {static_cast<std::int32_t>(child.behavior), static_cast<std::int32_t>(number), static_cast<std::int32_t>(number)};
    const auto put = [&values](std::uint32_t value) {
        values.push_back(static_cast<std::int32_t>(value));
        return static_cast<std::uint32_t>(values.size() - 1);
    };
    // An address is read at an offset of Frame::ref.
    const auto ref = [&put](std::uint32_t n) { return put(n * static_cast<std::uint32_t>(sizeof(void*))); };
    const auto place = [&](Place& p) {
        if (has_place(p))
            p.at = p.where == Place::Where::Ref ? ref(p.at) : put(p.at);
    };
    for (auto* const list : {&form.shape.in, &form.shape.out, &form.shape.local})
        for (SiteShape::Operand& o : *list) {
            place(o.place);
            for (Place& copy : o.copies)
                place(copy);
        }
    place(form.shape.target);
    form.shape.manager = site_row(block.function)->site.manager != program::Guid{} ? ref(shape.manager) : 0;
    for (std::uint32_t& port : form.shape.ports)  // the last ones: a site_stencil's outputs come behind them
        port = put(port);
    return form;
}

std::string form_line(const SiteForm& form) {
    std::string out = form.name() + ':';
    for (const std::uint32_t word : form.words())
        out += std::format(" {}", word);
    return out;
}

std::optional<SiteForm> read_form(std::string_view line) {
    const std::size_t colon = line.find(':');
    if (colon == std::string_view::npos)
        return std::nullopt;
    std::vector<std::uint32_t> words;
    const char* const end = line.data() + line.size();
    for (const char* at = line.data() + colon + 1; at != end;) {
        std::uint32_t word = 0;
        const auto [behind, error] = std::from_chars(at + (*at == ' '), end, word);
        if (error != std::errc())
            return std::nullopt;
        words.push_back(word);
        at = behind;
    }
    Reader in(words);
    SiteForm form;
    form.function.prototype = in.guid();
    form.function.version = in.number();
    form.function.name = in.text();
    form.asked = in.number() != 0;
    form.outputs = in.number();
    form.shape = in.shape();
    return in.all_read() && may_have_site(form.function) ? std::optional(form) : std::nullopt;
}

std::vector<std::string> fixed_stencils() {
    std::vector<std::string> names;
    for (const StepRow& row : step_table())
        names.push_back(row.name);
    names.insert(names.end(), {"begin", "next", "waiting", "visited_graph", "visited_site", "call_graph", "call_kernel", "call"});
    return names;
}

std::vector<std::string> large_stencils() {
    std::vector<std::string> names;
    for (const StepRow& row : step_table())
        names.push_back(large_name(row.name, true));
    names.insert(names.end(), {"large_begin", "large_next", "load_half", "store_half"});  // Large
    return names;
}

std::string stencil_source(std::span<const SiteForm> forms) {
    std::string out =
        "// Written by src/lean/stencil_source.cpp for tools/stencils; not to be edited.\n"
        "#define RECK2_STENCILS\n"
        "#include \"reck2/blocks/module.hpp\"\n";
    std::set<std::string> sources;
    for (const SiteForm& form : forms)
        sources.insert(site_row(form.function)->kernel);
    for (const std::string& source : sources)
        out += std::format("#include \"headers/{}\"\n", source);
    out += "#include \"reck2/blocks/site_view.hpp\"\n#include \"reck2/blocks/stencil.hpp\"\n";

    for (std::size_t i = 0; i < step_table().size(); ++i)
        out += step_stencil(static_cast<Step>(i));
    out += begin_stencil() + next_stencil();
    out += stencil("waiting", "opened |= " + filled(WaitingText, {hole(0)}) + ";\n" + Next);
    // What a counted library has in the child's text (blocks/counted.hpp); a site is where the script is by then.
    const std::string visited = std::format("f.host->visited({});\n{}", hole(0), Next);
    out += stencil("visited_graph", visited);
    out += stencil("visited_site", std::format("h.at = {};\nh.opened = 0;\n{}", hole(0), visited));
    out += "namespace Any {\n" + child_constants() + "RECK2_STENCIL_GRAPH\n}\n";
    for (const auto& [name, by] : {std::pair("call_graph", By::Graph), std::pair("call_kernel", By::Kernel), std::pair("call", By::Call)})
        out += child_stencil(name, {by}, "Any");
    std::string fill;
    for (std::size_t i = 0; i < forms.size(); ++i) {
        out += site_stencil(forms[i], i);
        if (const char* const function = site_row(forms[i].function)->site.fill)
            fill += std::format("    RECK2_FILL(Site_{}, {})\n", i, function);
    }
    out += "RECK2_STENCIL_START {\n" + fill + "}\n";

    out += "#if !defined(__x86_64__)  // a table without them has no graph for them\n#include \"reck2/blocks/stencil_large.hpp\"\n";
    for (std::size_t i = 0; i < step_table().size(); ++i)
        out += step_stencil(static_cast<Step>(i), true);
    out += begin_stencil(true) + next_stencil(true);
    const std::string half = std::format("own_state<std::uint32_t>(s, {})", hole(0));
    out += stencil("load_half", std::format("one = {};\n{}", half, Next)) + stencil("store_half", std::format("{} = one;\n{}", half, Next));
    return out + "#endif\n";
}

std::string stencil_digits(std::span<const SiteForm> forms) {
    Words text;
    text.put(std::string_view(stencil_source(forms)));
    return key_digits(text.words);
}

std::string indexed_source(std::span<const SiteForm> forms) {
    std::string out = "#define RECK2_STENCILS\n#include \"reck2/blocks/module.hpp\"\n";
    std::set<std::string> sources;
    for (const SiteForm& form : forms)
        sources.insert(site_row(form.function)->kernel);
    for (const auto& file : sources)
        out += std::format("#include \"headers/{}\"\n", file);
    out += R"(#include "reck2/blocks/site_view.hpp"
// Share the compact holes and entrance, but only pass the frame and script between steps.
#define reck2_next compact_next
#define reck2_other compact_other
#include "reck2/blocks/stencil.hpp"
#undef reck2_next
#undef reck2_other
#include "reck2/lean/indexed_stencils.hpp"
#undef RECK2_STATE_PARAMETERS
#undef RECK2_STATE
#if defined(__x86_64__) || defined(__aarch64__)
#define RECK2_STATE_PARAMETERS const Frame* frame, const std::byte* s
#define RECK2_STATE frame, s
#else
#define RECK2_STATE_PARAMETERS const std::byte* s
#define RECK2_STATE s
#endif
extern "C" __attribute__((RECK2_CONVENTION)) bool reck2_next(RECK2_STATE_PARAMETERS);
extern "C" __attribute__((RECK2_CONVENTION)) bool reck2_other(RECK2_STATE_PARAMETERS);
using Entry = decltype(&reck2_next);
#define INDEXED_BEGIN RECK2_STENCIL_BEGIN auto& run = *static_cast<regions::Run*>(f.work); auto& step = run.step;
)";
    const auto emit = [&](const char* name, const std::string& text) { out += stencil(name, text, "INDEXED_BEGIN"); };
    emit("indexed_begin", "step.graph = Procedure;\nstep.masks = &g;\nstep.next = regions::Tail;\n"
                          "step.work.begin(step.graph);\n" + Next);
    emit("indexed_dispatch", R"(if (h.changed) [[unlikely]]
    return regions::leave(step, run.procedures);
step.cached = step.next != regions::Tail;
if (step.cached) {
    step.child = step.next;
    step.next = regions::Tail;
} else {
    step.child = step.work.pop(step.graph, f.limit);
    if (step.child == regions::Tail)
        RECK2_GO(reck2_other);
    if (step.child == regions::Limit) [[unlikely]]
        return regions::leave(step, run.procedures);
}
const auto sections = reinterpret_cast<const Entry* const*>(reck2_children);
RECK2_GO(sections[step.child / regions::RegionSize][step.child % regions::RegionSize]);)");
    emit("indexed_tail", "step.again = step.work.tail(step.graph);\n" + Next);
    emit("indexed_return", "step.graph = Procedure;\nstep.masks = &g;\nstep.child = V0;\n"
                           "step.ports(run.children[V1]);\n" + Next);
    emit("indexed_end", "return step.again;");
    emit("indexed_visit", "h.at = V0;\nh.opened = 0;\nf.host->visited(h.at);\n" + Next);
    emit("indexed_call", "step.call(run.children[V1], run.active);\n" + Next);
    emit("indexed_kernel", "step.kernel(run.children[V1], run.active);\n" + Next);
    std::string fill;
    for (std::size_t i = 0; i < forms.size(); ++i) {
        out += site_stencil(forms[i], i, true);
        if (const char* const function = site_row(forms[i].function)->site.fill)
            fill += std::format("    RECK2_FILL(Site_{}, {})\n", i, function);
    }
    // Use the same baseline bit scans as the other x86 stencils. Include this last,
    // since it also changes the convention of the stencils that follow it.
    return out + "RECK2_STENCIL_START {\n" + fill + "}\n"
                 "#if defined(_M_IX86)\n#include \"reck2/blocks/stencil_large.hpp\"\n#endif\n";
}

std::string indexed_digits(std::span<const SiteForm> forms) {
    Words text;
    text.put(std::uint32_t{RECK2_INDEXED_REVISION});
    text.put(std::string_view(indexed_source(forms)));
    return key_digits(text.words);
}

}  // namespace reck2::lean
