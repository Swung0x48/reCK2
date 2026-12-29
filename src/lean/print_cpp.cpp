#include "reck2/lean/print_cpp.hpp"

#include "reck2/codec/binary.hpp"

#include <algorithm>
#include <format>
#include <optional>
#include <set>
#include <string_view>
#include <utility>

#include "reck2/lean/block_table.hpp"
#include "reck2/lean/body.hpp"
#include "reck2/lean/native.hpp"
#include "site_text.hpp"
#include "steps.hpp"
#include "words.hpp"

#ifndef RECK2_PRINTER_REVISION
#error "include src/lean/printer_revision.cmake where this file is compiled"
#endif

namespace reck2::lean {

namespace {

using Where = Place::Where;

// Part of an identifier.
std::string identifier(std::string_view name) {
    std::string out;
    for (const char c : name)
        out += (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ? c : '_';
    return out;
}
// A name out of the script, for a comment to the end of the line: nothing in it ends the line or joins the next one.
std::string quoted(std::string_view name) {
    std::string out;
    for (const char c : name)
        out += c >= ' ' && c <= '~' && c != '\\' ? c : '?';
    return '"' + out + '"';
}

// The constants of a printed script. A behavior is its kind and its number, and what is its own stands in the
// namespace of that name: Test_19::In_0 a port, Test_19::pIn_1 a parameter, by CK's index.
class Names {
public:
    Names(const Compiled& script, const Placement& placement) : script_(script), source_(script.source), placement_(placement) {
        for (std::uint32_t b = 0; b < source_.behaviors.size(); ++b)
            behaviors_.push_back(std::format("{}_{}", kind(source_.behaviors[b]), b));
        for (std::uint32_t io = 0; io < source_.ios.size(); ++io)
            ports_.push_back(port_of(io));
        // A value belongs to the block that writes or keeps it. One that no site has gets a name of its own.
        each_site([this](std::uint32_t b, const SiteShape& shape) {
            for (std::size_t i = 0; i < shape.out.size(); ++i)
                add(own_, std::format("pOut_{}", i), b, shape.out[i].place);
            for (std::size_t i = 0; i < shape.local.size(); ++i)
                add(own_, std::format("pLocal_{}", i), b, shape.local[i].place);
        });
        each_site([this](std::uint32_t b, const SiteShape& shape) {
            for (std::size_t i = 0; i < shape.in.size(); ++i)
                share(shape.in[i].place, std::format("{} pIn_{}", behaviors_[b], i));
            share(shape.target, behaviors_[b] + " Target");
            for (std::size_t i = 0; i < shape.out.size(); ++i)
                for (const Place& to : shape.out[i].copies)
                    share(to, std::format("from {} pOut_{}", behaviors_[b], i));
        });
    }

    const std::string& behavior(std::uint32_t b) const { return behaviors_[b]; }
    const std::string& graph(std::uint32_t procedure) const { return behaviors_[script_.outline.graphs[procedure].behavior]; }
    std::string port(std::uint32_t io) const { return std::format("{}::{}", behaviors_[source_.ios[io].owner], ports_[io]); }
    std::string delay(std::uint32_t procedure, std::uint32_t n) const { return std::format("{}::Delay_{}", graph(procedure), n); }
    std::string value(const Place& place) const {
        if (const Value* const v = find(own_, place))
            return std::format("{}::{}", behaviors_[v->behavior], v->name);
        return find(shared_, place)->name;
    }
    // The script's own name for it, where that says more than the kind.
    std::string comment(std::uint32_t b) const {
        const std::string name = placement_.behavior_name(b);
        return name.empty() || identifier(name) == kind(source_.behaviors[b]) ? "" : "  // " + quoted(name);
    }
    // All of them but what a site calls its inputs and copies.
    std::string definitions() const {
        std::string out;
        for (const Value& v : shared_)
            out += definition(v);
        for (std::uint32_t b = 0; b < behaviors_.size(); ++b)
            out += definitions(b);
        return out;
    }

private:
    struct Value {
        std::string name;
        std::uint32_t behavior;  // of own_
        Place place;
        std::string readers;  // of shared_
    };
    using Values = std::vector<Value>;

    static std::string kind(const Source::Behavior& behavior) {
        const BlockRow* const row = behavior.graph ? nullptr : block_row(behavior.function.prototype, behavior.function.version);
        if (!row)
            return behavior.graph ? "Graph" : "Block";
        return (row->name[0] <= '9' ? "Block_" : "") + identifier(row->name);  // 2D Text
    }
    // The source has the index of an output, the shape of a site that of an input. Without either: the IO's own number.
    std::string port_of(std::uint32_t io) const {
        const Source::Io& it = source_.ios[io];
        if (it.owner == None)
            return {};
        const std::vector<std::uint32_t>& outputs = source_.behaviors[it.owner].outputs;
        if (const auto at = std::ranges::find(outputs, io); at != outputs.end())
            return std::format("Out_{}", at - outputs.begin());
        if (const SiteShape* const shape = it.input ? site_of(script_.source, placement_, it.owner) : nullptr)
            if (const auto at = std::ranges::find(shape->ports, placement_.port(io)); at != shape->ports.end())
                return std::format("In_{}", at - shape->ports.begin());
        return std::format("{}_io{}", it.input ? "In" : "Out", io);
    }

    template <typename F>
    void each_site(const F& one) {
        for (std::uint32_t b = 0; b < source_.behaviors.size(); ++b)
            if (const SiteShape* const shape = site_of(script_.source, placement_, b))
                one(b, *shape);
    }
    static const Value* find(const Values& list, const Place& place) {
        const auto at = std::ranges::find(list, place, &Value::place);
        return at == list.end() ? nullptr : &*at;
    }
    static void add(Values& list, std::string name, std::uint32_t behavior, const Place& place) {
        if (has_place(place) && !find(list, place))
            list.push_back({std::move(name), behavior, place, {}});
    }
    void share(const Place& place, const std::string& reader) {
        if (!has_place(place) || find(own_, place))
            return;
        add(shared_, std::format("Value_{}", shared_.size()), None, place);
        std::string& readers = shared_[static_cast<std::size_t>(find(shared_, place) - shared_.data())].readers;
        readers += (readers.empty() ? "" : ", ") + reader;
    }

    static std::string definition(const Value& v) {
        return value_constants(v.name, v.place, std::to_string(v.place.at), std::to_string(v.place.size), v.readers);
    }
    static std::string offset(std::string_view name, std::uint32_t at, const std::string& more = {}) {
        return constant("std::uint32_t", name, std::to_string(at), more);
    }
    static std::string bit(std::string_view name, std::size_t n) {
        return constant("std::uint64_t", name, std::format("std::uint64_t{{1}} << {}", n));
    }

    std::string definitions(std::uint32_t b) const {
        std::string out = std::format("namespace {} {{{}\n", behaviors_[b], comment(b));
        out += offset("Number", b);
        const std::vector<Procedure>& procedures = script_.code().procedures;
        for (std::uint32_t p = 0; p < procedures.size(); ++p) {
            const Body& body = script_.code().bodies[p];
            if (procedures[p].graph == b)
                out += graph_definitions(p);
            for (std::size_t n = 0; n < body.children.size(); ++n)
                if (body.children[n].behavior == b) {
                    out += constant("std::uint8_t", "Child", std::to_string(n), "of " + graph(p));
                    out += bit("Bit", n);
                    if (!body.flat)
                        out += constant("std::int32_t", "Priority", std::to_string(body.children[n].priority));
                }
        }
        out += port_definitions(b);
        for (const Value& v : own_)
            if (v.behavior == b)
                out += definition(v);
        return out + "}\n";
    }
    std::string graph_definitions(std::uint32_t p) const {
        std::string out = offset("Procedure", p) + offset("GraphAt", placement_.graph(p)) + offset("QueueAt", placement_.queue(p));
        const std::vector<Body::Delay>& delays = script_.code().bodies[p].delays;
        for (std::size_t n = 0; n < delays.size(); ++n) {
            const Source::Link& link = source_.links[delays[n].link];
            out += std::format("namespace Delay_{} {{  // {} to {}\n", n, port(link.start), port(link.end));
            out += bit("Bit", n) + offset("CountdownAt", placement_.countdown(delays[n].link));
            out += constant("int", "Turns", std::to_string(link.delay)) + "}\n";
        }
        return out;
    }
    std::string port_definitions(std::uint32_t b) const {
        struct Port {
            std::string name;
            std::uint32_t at;
            std::string said;
        };
        std::vector<Port> ports;
        if (const SiteShape* const shape = site_of(script_.source, placement_, b))  // also the inputs no link leads to
            for (std::size_t i = 0; i < shape->ports.size(); ++i)
                ports.push_back({std::format("In_{}", i), shape->ports[i], {}});
        for (std::uint32_t io = 0; io < ports_.size(); ++io) {
            if (source_.ios[io].owner != b)
                continue;
            const auto at = std::ranges::find(ports, ports_[io], &Port::name);
            Port& port = at != ports.end() ? *at : ports.emplace_back(ports_[io], placement_.port(io));
            port.said = placement_.port_name(io);
        }
        std::string out;
        for (const Port& p : ports)
            out += offset(p.name, p.at, p.said.empty() ? "" : quoted(p.said));
        for (std::size_t i = 0; i < source_.behaviors[b].outputs.size(); ++i)
            out += bit(std::format("Opened_{}", i), i);
        return out;
    }

    const Compiled& script_;
    const Source& source_;
    const Placement& placement_;
    std::vector<std::string> behaviors_;
    std::vector<std::string> ports_;  // by IO, without the behavior
    Values own_, shared_;
};

class Printer : GraphWalk<Printer> {
public:
    Printer(const std::string& name, const Compiled& script, const Placement& placement)
        : GraphWalk(script, placement), name_(name), names_(script, placement) {}

    std::string all() {
        out_ = "// Printed by src/lean/print_cpp.cpp; not to be edited. A behavior is <kind>_<number>, a name in quotes its own in\n"
               "// the script. In, Out: its ports. pIn, pOut, pLocal: its parameters; Value: one of no block here.\n";
        includes();
        // Unnamed: what no site calls of its block's source, the callbacks for one, is not compiled then.
        out_ += std::format("namespace {{\nnamespace script_{} {{\nusing namespace reck2::lean::native;\n{}", name_, names_.definitions());
        std::string fill;
        for (std::uint32_t b = 0; b < source_.behaviors.size(); ++b)
            if (const SiteShape* const shape = site_of(script_.source, placement_, b)) {
                const BlockRow& row = *site_row(source_.behaviors[b].function);
                site(b, row, *shape);
                if (row.site.fill)
                    fill += std::format("    RECK2_FILL({}, {})\n", names_.behavior(b), row.site.fill);
            }
        // A child graph has a higher number than the graph it is in.
        for (std::uint32_t p = static_cast<std::uint32_t>(bodies_.size()); p-- > 0;)
            graph(p);
        out_ += std::format("inline void prepare() {{\n{}}}\nconstexpr std::uint32_t Key[] = {{", fill);
        const std::vector<std::uint32_t> key = key_of(script_, placement_);
        for (std::size_t i = 0; i < key.size(); ++i)
            out_ += std::format("{}{},", i % 24 == 0 ? "\n" : "", key[i]);
        const std::string symbol = code_symbol(key_digits(key));
        out_ += std::format("\n}};\n}}\n}}\nextern const reck2::lean::native::Code {};\n", symbol);
        out_ += std::format("const reck2::lean::native::Code {0} = {{script_{1}::Key, script_{1}::{2}::run, script_{1}::prepare}};\n",
                            symbol, name_, names_.graph(0));
        return std::move(out_);
    }

private:
    friend class GraphWalk<Printer>;

    // The headers of the sources of its sites (reck2_module_kit, src/blocks/CMakeLists.txt) come before any
    // site: inside one, their names would mean the site's classes.
    void includes() {
        std::set<std::string> sources;
        for (std::uint32_t b = 0; b < source_.behaviors.size(); ++b)
            if (site_of(script_.source, placement_, b))
                sources.insert(site_row(source_.behaviors[b].function)->kernel);
        if (sources.empty()) {
            out_ += "#include \"reck2/lean/native_steps.hpp\"\n";
            return;
        }
        out_ += "#include \"reck2/blocks/module.hpp\"\n";
        for (const std::string& source : sources)
            out_ += std::format("#include \"headers/{}\"\n", source);
        out_ += "#include \"reck2/blocks/site_view.hpp\"\n";
    }

    void site(std::uint32_t b, const BlockRow& row, const SiteShape& shape) {
        const std::string& own = names_.behavior(b);
        const auto constant = [&](const std::string& name, const Place& place) -> std::optional<std::pair<std::string, std::string>> {
            const std::string value = names_.value(place);
            if (value == std::format("{}::{}", own, name))
                return std::nullopt;
            return std::pair(value, value + "_size");
        };
        out_ += SiteText{own, source_.behaviors[b].function.name, constant}.of(row, shape);
    }

    // --- Graphs.

    void text(std::string_view lines) {
        for (std::size_t at = 0; at <= lines.size();) {
            const std::size_t end = std::min(lines.find('\n', at), lines.size());
            out_.append(static_cast<std::size_t>(depth_) * 4, ' ').append(lines.substr(at, end - at)) += '\n';
            at = end + 1;
        }
    }
    std::string child_name(std::uint32_t n) const { return names_.behavior(body_->children[n].behavior); }
    std::string name_of(Arg arg) const {
        using enum Arg::What;
        switch (arg.what) {
        case Port: return names_.port(arg.n);
        case Child: return child_name(arg.n) + "::Child";
        case Bit: return child_name(arg.n) + "::Bit";
        case Opened: return std::format("{}::Opened_{}", child_name(child_), arg.n);
        case Countdown: return names_.delay(p_, arg.n) + "::CountdownAt";
        case Turns: return names_.delay(p_, arg.n) + "::Turns";
        case Delay: return names_.delay(p_, arg.n) + "::Bit";
        }
        return {};
    }
    std::string with_names(Step step, std::initializer_list<Arg> args) const {
        std::vector<std::string> names;
        for (const Arg arg : args)
            names.push_back(name_of(arg));
        return filled(step_table()[static_cast<std::size_t>(step)].text, names);
    }
    static std::string any(const std::vector<std::string>& words) {
        std::string out;
        for (const std::string& word : words)
            out += (out.empty() ? "" : " | ") + word;
        return out;
    }

    // What the walk calls.
    void begin() {
        text(std::format("namespace {} {{\ninline bool run(const Frame& f) {{", names_.graph(p_)));
        depth_ = 1;
        text(BeginText);
        if (!body_->flat) {
            std::string list;
            for (std::uint32_t n = 0; n < body_->children.size(); ++n)
                list += child_name(n) + "::Priority, ";
            text(std::format("static constexpr std::int32_t priority[] = {{{}}};", list));
        }
    }
    void end() {
        depth_ = 0;
        text("}\n}");
    }
    void label(const std::string& name) {
        depth_ = 0;
        text(name + ":");
        depth_ = 1;
    }
    void step(Step step, std::initializer_list<Arg> args) { text(with_names(step, args)); }
    template <typename F>
    void when(const std::string& condition, const F& inside) {
        text("if (" + condition + ") {");
        ++depth_;
        inside();
        --depth_;
        text("}");
    }
    template <typename F>
    void when(Step step, std::initializer_list<Arg> args, const F& inside) {
        when(with_names(step, args), inside);
    }
    template <typename F>
    void when_any(const std::vector<std::uint32_t>& inputs, const F& inside) {
        std::vector<std::string> ports;
        for (const std::uint32_t io : inputs)
            ports.push_back(std::format("at<std::uint32_t>(s, {})", names_.port(io)));
        when("(" + any(ports) + ") != 0", inside);
    }
    void next() {
        label("next");
        text(filled(NextText, {"goto tail;", "std::uint64_t"}));
        text("switch (child) {");
        for (std::uint32_t n = 0; n < body_->children.size(); ++n)
            text(std::format("case {0}::Child: goto {0};", child_name(n)));
        text("default: RECK2_NOWHERE;\n}");
    }
    void child(std::uint32_t n) {
        child_ = n;
        label(child_name(n));
        out_.pop_back();
        out_ += names_.comment(body_->children[n].behavior) + '\n';
    }
    void call(std::uint32_t n, const ChildCall& call) { text(child_text(call, child_name(n))); }
    void go_child(std::uint32_t n) { text(std::format("goto {};", child_name(n))); }
    void go_next() { text("goto next;"); }
    void tail() { label("tail"); }
    void waits(const std::vector<std::uint32_t>& delays) {
        std::vector<std::string> waiting;
        for (const std::uint32_t n : delays)
            waiting.push_back(filled(WaitingText, {name_of({Arg::What::Countdown, n})}));
        text(std::format("std::uint32_t waits = {};", any(waiting)));
    }

    const std::string& name_;
    const Names names_;
    std::string out_;
    int depth_ = 0;
    std::uint32_t child_ = 0;  // whose segment is being printed
};

}  // namespace

bool may_have_site(const Source::Function& function) {
    return site_row(function) != nullptr;
}

// A value without a place is asked of CK, and an operation behind it can do anything.
bool may_be_left_after(const Source& script, const Body::Child& child, const SiteShape* site) {
    const auto asks = [](const std::vector<SiteShape::Operand>& list) {
        return std::ranges::any_of(list, [](const SiteShape::Operand& o) { return o.place.where == Where::None; });
    };
    if (!site || !child.kernel)
        return true;
    const SiteRow& row = site_row(script.behaviors[child.behavior].function)->site;
    return row.at_rest || row.copies || asks(site->in) || asks(site->out) || asks(site->local) ||
           (site->target.where == Where::None && site->target_class != 0);
}

std::vector<std::uint32_t> key_of(const Compiled& script, const Placement& placement) {
    Words key;
    key.put(std::uint32_t{RECK2_PRINTER_REVISION});
    const Source& source = script.source;
    key.put(static_cast<std::uint32_t>(source.behaviors.size()));
    for (std::uint32_t b = 0; b < source.behaviors.size(); ++b) {
        const Source::Behavior& behavior = source.behaviors[b];
        key.put(behavior.graph ? 1u : 0u);
        key.put(static_cast<std::uint32_t>(behavior.priority));
        key.put(behavior.function.prototype);
        key.put(behavior.function.version);
        key.put(std::string_view(behavior.function.name));
        key.put(behavior.function.host != 0 ? 1u : 0u);  // the number is this process's
        key.put(behavior.outputs);
        key.put(behavior.links);
        key.put(behavior.children);
        key.put(behavior.subs);
        const SiteShape* const shape = site_of(script.source, placement, b);
        key.put(shape ? 1u : 0u);
        if (shape)
            key.put(*shape);
    }
    key.put(static_cast<std::uint32_t>(source.ios.size()));
    for (std::uint32_t i = 0; i < source.ios.size(); ++i) {
        key.put(source.ios[i].owner);
        key.put(source.ios[i].input ? 1u : 0u);
        key.put(source.ios[i].links);
        key.put(placement.port(i));
    }
    key.put(static_cast<std::uint32_t>(source.links.size()));
    for (std::uint32_t l = 0; l < source.links.size(); ++l) {
        key.put(source.links[l].start);
        key.put(source.links[l].end);
        key.put(static_cast<std::uint32_t>(source.links[l].delay));
        key.put(placement.countdown(l));
    }
    for (std::uint32_t p = 0; p < script.outline.graphs.size(); ++p) {
        key.put(placement.graph(p));
        key.put(placement.queue(p));
    }
    key.put(source.options.kernels ? 1u : 0u);
    if (source.options.wide)
        key.put(std::string_view("indexed"));
    return key.words;
}

std::string key_digits(std::span<const std::uint32_t> key) {
    return std::format("{:016x}", codec::hash(key));
}

std::string code_symbol(std::string_view digits) {
    return std::format("reck2_code_{}", digits);
}

bool can_print(const Compiled& script) {
    const auto& options = script.source.options;
    if (options.wide || (options.owned && !script.outline.layout.bytes))
        return false;
    const auto& bodies = script.code().bodies;
    return !bodies.empty() && std::ranges::all_of(bodies, [](const Body& b) {
        return b.refusal == Refusal::No && b.compact();
    });
}

std::string print_cpp(const std::string& name, const Compiled& script, const Placement& placement) {
    return can_print(script) ? Printer(name, script, placement).all() : std::string();
}

}  // namespace reck2::lean
