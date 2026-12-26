#include "reck2/lean/print_cpp.hpp"

#include "reck2/codec/binary.hpp"

#include <algorithm>
#include <format>
#include <set>
#include <string_view>
#include <utility>

#include "reck2/lean/block_table.hpp"
#include "reck2/lean/body.hpp"
#include "reck2/lean/native.hpp"

#ifndef RECK2_PRINTER_REVISION
#error "include src/lean/printer_revision.cmake where this file is compiled"
#endif

namespace reck2::lean {

namespace {

using Where = Place::Where;

bool has_place(const Place& p) {
    return p.where == Where::State || p.where == Where::Ref;
}

const BlockRow* row_of(const Source::Function& f) {
    const BlockRow* const row = f.host == 0 ? block_row(f.prototype, f.version) : nullptr;
    const bool known = row && (f.name.empty() || (row->stand_in && f.name == row->stand_in));
    return known && row->kernel && row->site.function && row->wait != Wait::Called ? row : nullptr;
}

// A null shape where the block gets no site, whatever the host says.
const SiteShape* site_of(const Compiled& script, const Placement& placement, std::uint32_t behavior) {
    return may_have_site(script.source.behaviors[behavior].function) ? placement.site(behavior) : nullptr;
}

std::string guid(program::Guid g) {
    return std::format("CKGUID({:#x}, {:#x})", g.d1, g.d2);
}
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

// The constants of a printed script. A behaviour is its kind and its number, and what is its own stands in the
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
    // The two constants of a value. Not one of a struct: MSVC folds its members late, and other code comes out.
    static std::string definition(const std::string& name, const Place& place, const std::string& at, const std::string& size,
                                  const std::string& more = {}) {
        return number(place.where == Where::State ? "InBlock" : "ByAddress", name, at, more) + number("int", name + "_size", size);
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
        if (const SiteShape* const shape = it.input ? site_of(script_, placement_, it.owner) : nullptr)
            if (const auto at = std::ranges::find(shape->ports, placement_.port(io)); at != shape->ports.end())
                return std::format("In_{}", at - shape->ports.begin());
        return std::format("{}_io{}", it.input ? "In" : "Out", io);
    }

    template <typename F>
    void each_site(const F& one) {
        for (std::uint32_t b = 0; b < source_.behaviors.size(); ++b)
            if (const SiteShape* const shape = site_of(script_, placement_, b))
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
        return definition(v.name, v.place, std::to_string(v.place.at), std::to_string(v.place.size), v.readers);
    }
    // A constant of a behaviour; `more`: a comment.
    static std::string number(std::string_view type, std::string_view name, const std::string& value, const std::string& more = {}) {
        return std::format("inline constexpr {} {} = {};{}{}\n", type, name, value, more.empty() ? "" : "  // ", more);
    }
    static std::string offset(std::string_view name, std::uint32_t at, const std::string& more = {}) {
        return number("std::uint32_t", name, std::to_string(at), more);
    }
    static std::string bit(std::string_view name, std::size_t n) {
        return number("std::uint64_t", name, std::format("std::uint64_t{{1}} << {}", n));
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
                    out += number("std::uint8_t", "Child", std::to_string(n), "of " + graph(p));
                    out += bit("Bit", n);
                    if (!body.flat)
                        out += number("std::int32_t", "Priority", std::to_string(body.children[n].priority));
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
            out += number("int", "Turns", std::to_string(link.delay)) + "}\n";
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
        if (const SiteShape* const shape = site_of(script_, placement_, b))  // also the inputs no link leads to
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
    std::vector<std::string> ports_;  // by IO, without the behaviour
    Values own_, shared_;
};

class Printer {
public:
    Printer(const std::string& name, const Compiled& script, const Placement& placement)
        : name_(name), script_(script), source_(script.source), bodies_(script.code().bodies), placement_(placement), names_(script, placement) {}

    std::string all() {
        out_ = "// Printed by src/lean/print_cpp.cpp; not to be edited. A behaviour is <kind>_<number>, a name in quotes its own in\n"
               "// the script. In, Out: its ports. pIn, pOut, pLocal: its parameters; Value: one of no block here.\n";
        includes();
        // Unnamed: what no site calls of its block's source, the callbacks for one, is not compiled then.
        out_ += std::format("namespace {{\nnamespace script_{} {{\nusing namespace reck2::lean::native;\n{}", name_, names_.definitions());
        std::string fill;
        for (std::uint32_t b = 0; b < source_.behaviors.size(); ++b)
            if (const SiteShape* const shape = site_of(script_, placement_, b)) {
                const BlockRow& row = *row_of(source_.behaviors[b].function);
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
    // The headers of the sources of its sites (reck2_module_kit, src/blocks/CMakeLists.txt) come before any
    // site: inside one, their names would mean the site's classes.
    void includes() {
        std::set<std::string> sources;
        for (std::uint32_t b = 0; b < source_.behaviors.size(); ++b)
            if (site_of(script_, placement_, b))
                sources.insert(row_of(source_.behaviors[b].function)->kernel);
        if (sources.empty()) {
            out_ += "#include \"reck2/lean/native_steps.hpp\"\n";
            return;
        }
        out_ += "#include \"reck2/blocks/module.hpp\"\n";
        for (const std::string& source : sources)
            out_ += std::format("#include \"headers/{}\"\n", source);
        out_ += "#include \"reck2/blocks/site_view.hpp\"\n";
    }

    void text(int depth, const std::string& line) { out_ += std::string(static_cast<std::size_t>(depth) * 4, ' ') + line + "\n"; }

    // --- Sites.

    // Of the value with this name.
    static std::string address(const std::string& name, const Place& place) {
        return place.where == Where::State ? "s + " + name : std::format("static_cast<std::byte*>(ref[{}])", name);
    }
    // A function of a constant number: a switch folds where a table does not.
    template <typename T, typename F>
    void choice(const char* head, const std::vector<T>& list, const char* otherwise, const F& one) {
        out_ += std::format("RECK2_INLINE {} {{\n    switch (i) {{\n", head);
        for (std::size_t i = 0; i < list.size(); ++i)
            if (const std::string answer = one(list[i], i); answer != otherwise)
                out_ += std::format("    case {}: {}\n", i, answer);
        out_ += std::format("    default: {}\n    }}\n}}\n", otherwise);
    }
    // One asked only with a number the list has (has_input in site_view.inc): the default is the most common answer, and
    // what all share needs no switch.
    template <typename T, typename F>
    void common_choice(const char* head, const std::vector<T>& list, const char* of_none, const F& one) {
        std::vector<std::string> answers;
        for (const T& item : list)
            answers.push_back(one(item));
        const auto common = std::ranges::max_element(answers, {}, [&](const std::string& a) { return std::ranges::count(answers, a); });
        choice(head, answers, common == answers.end() ? of_none : common->c_str(), [](const std::string& a, std::size_t) { return a; });
    }
    // The input parameters. A block may go over them in a loop (Test), and MSVC unrolls that, or leaves a short one, only
    // when the answers in it are small: no switch where one answer or a table will do.
    void inputs(const std::vector<SiteShape::Operand>& in) {
        using Operand = SiteShape::Operand;
        constexpr const char* At = "std::byte* in_at([[maybe_unused]] State s, [[maybe_unused]] Refs ref, int i)";
        const auto alike = [&](const Operand& o) { return has_place(o.place) && o.place.where == in[0].place.where; };
        if (!in.empty() && std::ranges::all_of(in, alike)) {
            std::string list;
            for (std::size_t i = 0; i < in.size(); ++i)
                list += std::format("{}pIn_{}", i == 0 ? "" : ", ", i);
            out_ += std::format("RECK2_INLINE {} {{\n    static constexpr std::uint32_t at[] = {{{}}};\n    return {};\n}}\n", At, list,
                                address("at[i]", in[0].place));
        } else {
            choice(At, in, "return nullptr;", [](const Operand& o, std::size_t i) {
                return has_place(o.place) ? std::format("return {};", address(std::format("pIn_{}", i), o.place)) : "return nullptr;";
            });
        }
        common_choice("constexpr int in_size(int i)", in, "return 0;", [&](const Operand& o) {
            if (!has_place(o.place))
                return std::string(o.place.where == Where::NoSource ? "return NoSource;" : "return 0;");
            const auto first = std::ranges::find_if(in, [&](const Operand& p) { return has_place(p.place) && p.place.size == o.place.size; });
            return std::format("return pIn_{}_size;", first - in.begin());
        });
        common_choice("CKGUID in_type(int i)", in, "return CKGUID(0, 0);",
                      [](const Operand& o) { return std::format("return {};", guid(o.type)); });
        std::set<std::string> floats;
        for (const Operand& o : in)
            if (o.from_float)
                floats.insert("type == " + guid(o.type));
        std::string any;
        for (const std::string& one : floats)
            any += (any.empty() ? "" : " || ") + one;
        out_ += std::format("RECK2_INLINE bool from_float([[maybe_unused]] CKGUID type) {{ return {}; }}\n", any.empty() ? "false" : any);
    }
    // One of these a behaviour that has a site: its namespace goes on here.
    void site(std::uint32_t b, const BlockRow& row, const SiteShape& shape) {
        using Operand = SiteShape::Operand;
        out_ += std::format("namespace {} {{\n", names_.behavior(b));
        out_ += std::format("inline constexpr int Inputs = {}, Outputs = {}, Ports = {}, Locals = {};\n", shape.in.size(), shape.out.size(),
                            shape.ports.size(), shape.local.size());
        const auto constant = [&](const std::string& name, const Place& place) {
            if (!has_place(place))
                return;
            if (const std::string value = names_.value(place); value != std::format("{}::{}", names_.behavior(b), name))
                out_ += Names::definition(name, place, value, value + "_size");
        };
        const auto constants = [&](const char* name, const std::vector<Operand>& list) {
            for (std::size_t i = 0; i < list.size(); ++i)
                constant(std::format("{}_{}", name, i), list[i].place);
        };
        const auto places = [&](const char* what, const char* name, const std::vector<Operand>& list) {
            const auto called = [&](std::size_t i) { return std::format("{}_{}", name, i); };
            constants(name, list);
            choice(std::format("std::byte* {}_at([[maybe_unused]] State s, [[maybe_unused]] Refs ref, int i)", what).c_str(), list, "return nullptr;",
                   [&](const Operand& o, std::size_t i) {
                       return has_place(o.place) ? std::format("return {};", address(called(i), o.place)) : "return nullptr;";
                   });
            choice(std::format("constexpr int {}_size(int i)", what).c_str(), list, "return 0;", [&](const Operand& o, std::size_t i) {
                return has_place(o.place) ? std::format("return {}_size;", called(i)) : o.place.where == Where::NoSource ? "return NoSource;" : "return 0;";
            });
        };
        const auto types = [&](const char* what, const std::vector<Operand>& list) {
            choice(std::format("CKGUID {}_type(int i)", what).c_str(), list, "return CKGUID(0, 0);",
                   [](const Operand& o, std::size_t) { return std::format("return {};", guid(o.type)); });
        };
        constants("pIn", shape.in);
        inputs(shape.in);
        places("out", "pOut", shape.out);
        types("out", shape.out);
        choice("constexpr CK_CLASSID out_class(int i)", shape.out, "return 0;",
               [](const Operand& o, std::size_t) { return std::format("return {};", o.object_class); });
        const auto copy = [](std::size_t i, std::size_t n) { return std::format("pOut_{}_copy_{}", i, n); };
        for (std::size_t i = 0; i < shape.out.size(); ++i)
            for (std::size_t n = 0; n < shape.out[i].copies.size(); ++n)
                constant(copy(i, n), shape.out[i].copies[n]);
        choice("void send([[maybe_unused]] State s, [[maybe_unused]] Refs ref, int i)", shape.out, "return;", [&](const Operand& o, std::size_t i) {
            std::string t;
            for (std::size_t n = 0; n < o.copies.size(); ++n)
                t += std::format("std::memcpy({}, {}, {}_size); ", address(copy(i, n), o.copies[n]), address(std::format("pOut_{}", i), o.place), copy(i, n));
            return t + "return;";
        });
        places("local", "pLocal", shape.local);
        places("target", "pTarget", {{shape.target, {}, 0, false, {}}});
        out_ += std::format("inline constexpr CK_CLASSID TargetClass = {};\n", shape.target_class);
        std::vector<std::string> ports;
        for (std::size_t i = 0; i < shape.ports.size(); ++i)
            ports.push_back(std::format("In_{}", i));
        choice("std::uint32_t& port([[maybe_unused]] State s, int i)", ports, "RECK2_NOWHERE;",
               [](const std::string& at, std::size_t) { return std::format("return at<std::uint32_t>(s, {});", at); });
        const bool manager = row.site.manager != program::Guid{};
        if (manager)
            out_ += std::format("inline constexpr std::uint32_t ManagerRef = {};\n", shape.manager);
        out_ += std::format("RECK2_INLINE void* manager([[maybe_unused]] Refs ref) {{ return {}; }}\n", manager ? "ref[ManagerRef]" : "nullptr");
        out_ += std::format("inline constexpr int Operation[2] = {{0, {}}};  // which one, whether its arguments change places\n", shape.swapped ? 1 : 0);
        out_ += "#include \"reck2/blocks/site_view.inc\"\n";
        if (row.site.manager_class)
            out_ += std::format("RECK2_SITE_MANAGER({})\n", row.site.manager_class);
        if (shape.operation)
            out_ += std::format("#include \"operations/{0}.inc\"\nRECK2_SITE_OPERATION({0})\n", shape.operation->function);
        // Declared inline before its source defines it: MSVC follows no request at the call (forceinline_calls) here.
        const auto source = [this](const char* function, const std::string& file) {
            out_ += std::format("RECK2_INLINE int {}(const CKBehaviorContext&);\n#include \"{}\"\n", function, file);
        };
        source(row.site.function, row.kernel);
        const std::string& stand_in = source_.behaviors[b].function.name;
        if (!stand_in.empty())
            source(row.stand_in, std::format("reck2/blocks/stand_ins/{}.inc", stand_in));
        out_ += std::format("RECK2_SITE({})\n}}\n", stand_in.empty() ? row.site.function : row.stand_in);
    }

    // --- Graphs.

    std::string port(std::uint32_t io) const { return std::format("at<std::uint32_t>(s, {})", names_.port(io)); }
    std::string child_name(std::uint32_t n) const { return names_.behavior(body_->children[n].behavior); }
    std::string bit(std::uint32_t n) const { return child_name(n) + "::Bit"; }
    std::string delay(std::uint32_t n, const char* what) const { return std::format("{}::{}", names_.delay(p_, n), what); }
    std::string countdown(std::uint32_t n) const { return std::format("at<Countdown>(s, {})", delay(n, "CountdownAt")); }
    static std::string any(const std::vector<std::string>& words) {
        std::string out;
        for (const std::string& word : words)
            out += (out.empty() ? "" : " | ") + word;
        return out;
    }

    void graph(std::uint32_t p) {
        p_ = p;
        body_ = &bodies_[p];
        child_ = 0;
        bits_ = false;  // the scan of its inputs comes before any child's segment
        const std::string& name = names_.graph(p);
        text(0, std::format("namespace {} {{", name));
        text(0, "inline bool run(const Frame& f) {");
        text(1, "std::byte* const s = f.s;");
        text(1, "[[maybe_unused]] Header& h = at<Header>(s, HeaderAt);");
        text(1, "Graph& g = at<Graph>(s, GraphAt);");
        text(1, "Queue& q = at<Queue>(s, QueueAt);");
        text(1, "std::uint64_t active = g.active, first = 0, queued = 0, late = 0;");
        text(1, "[[maybe_unused]] std::uint64_t opened = 0;");
        text(1, "[[maybe_unused]] bool again = false;");
        text(1, "std::uint32_t depth = 0;");
        text(1, "std::int32_t calls = 0;");
        if (!body_->flat) {
            std::string list;
            for (std::uint32_t n = 0; n < body_->children.size(); ++n)
                list += child_name(n) + "::Priority, ";
            text(1, std::format("static constexpr std::int32_t priority[] = {{{}}};", list));
        }
        if (!body_->inputs.empty()) {
            std::vector<std::string> ports;
            for (const std::uint32_t io : body_->inputs)
                ports.push_back(port(io));
            const bool several = ports.size() > 1;  // else the scan is that very test
            if (several)
                text(1, std::format("if (({}) != 0) {{", any(ports)));
            pc_ = body_->scan;
            segment(several ? 2 : 1, body_->begin);
            if (several)
                text(1, "}");
        }
        text(1, body_->flat ? "first = active;" : "first = active;\n    queue_all(q, first, queued, depth);");
        text(0, "next:");
        text(1, "std::uint32_t child;");
        text(1, "if (depth != 0) {");
        text(2, "child = q.child[--depth];");
        text(2, "queued &= ~(std::uint64_t{1} << child);");
        text(1, "} else if (first != 0) {");
        text(2, "child = static_cast<std::uint32_t>(std::countr_zero(first));");
        text(2, "first &= first - 1;");
        text(1, "} else {");
        text(2, "goto tail;");
        text(1, "}");
        text(1, "switch (child) {");
        for (std::uint32_t n = 0; n < body_->children.size(); ++n)
            text(1, std::format("case {0}::Child: goto {0};", child_name(n)));
        text(1, "default: RECK2_NOWHERE;");
        text(1, "}");
        for (std::uint32_t n = 0; n < body_->children.size(); ++n)
            child(n);
        tail();
        text(0, "}");
        text(0, "}");
    }

    void child(std::uint32_t n) {
        const Body::Child& c = body_->children[n];
        const std::string name = child_name(n), number = name + "::Number";
        const SiteShape* const shape = c.procedure == None ? site_of(script_, placement_, c.behavior) : nullptr;
        const auto run_site = [&] {
            text(1, std::format("RECK2_VISITED(f, {});", number));
            text(1, std::format("again = {}::site(f, {}, opened);", name, number));
        };
        const auto run_call = [&] { text(1, std::format("again = f.host->call({});", number)); };
        text(0, name + ":" + names_.comment(c.behavior));
        text(1, "save(g, q, active, first, queued, depth, late, calls);");
        text(1, "if (calls++ > f.limit) [[unlikely]]");
        text(2, std::format("return never_ends(f, q, Procedure, {}::Child);", name));
        child_ = n;
        bits_ = shape && !c.kernel;
        if (c.procedure != None) {
            text(1, std::format("RECK2_VISITED(f, {});", number));
            text(1, std::format("again = {}::run(f);", name));
        } else {
            text(1, std::format("h.at = {};", number));
            if (shape)
                text(1, "h.opened = 0;");
            if (shape && row_of(source_.behaviors[c.behavior].function)->site.at_rest) {
                text(1, std::format("if ({}) {{", at_rest(name, shape->ports.size())));
                run_site();
                text(1, "} else {");
                run_call();
                text(1, std::format("h.opened = opened = {};", taken(c.behavior)));
                text(1, "}");
            } else if (shape) {
                run_site();
            } else if (c.kernel) {
                text(1, "{");
                text(2, "bool more;");
                text(2, std::format("opened = f.host->kernel({}, more);", number));
                text(2, "again = more;");
                text(1, "}");
            } else {
                run_call();
            }
        }
        if (may_be_left_after(source_, c, shape)) {
            text(1, "if (h.changed != 0) [[unlikely]]");
            text(2, std::format("return f.host->left(Procedure, {}::Child, {}, again);", name, shape ? "h.opened" : c.kernel ? "opened" : "0"));
        }
        text(1, std::format("active = again ? active | {0} : active & ~{0};", bit(n)));
        pc_ = c.segment;
        segment(1, None);
        text(1, "goto next;");
    }

    // No input is on.
    static std::string at_rest(const std::string& name, std::size_t inputs) {
        std::vector<std::string> ports;
        for (std::size_t i = 0; i < inputs; ++i)
            ports.push_back(std::format("at<std::uint32_t>(s, {}::In_{})", name, i));
        return "(" + any(ports) + ") == 0";
    }
    // An output in `opened`.
    std::string opened(std::uint32_t output) const { return std::format("{}::Opened_{}", child_name(child_), output); }
    // What an ordinary call opened, as a site hands it over.
    std::string taken(std::uint32_t behavior) const {
        std::string bits;
        const std::vector<std::uint32_t>& outputs = source_.behaviors[behavior].outputs;
        for (std::uint32_t i = 0; i < outputs.size(); ++i)
            bits += (i == 0 ? "" : " | ") + std::format("(take({}) ? {} : 0)", port(outputs[i]), opened(i));
        return bits;
    }

    // CheckBehaviorActivity. A link with a delay of 1 is due in the Execute that fired it, unless its countdown says more.
    void tail() {
        text(0, "tail:");
        const auto open = [&](std::uint32_t n) {
            const Body::Delay& d = body_->delays[n];
            if (d.io != None)
                text(3, std::format("{} = PortOn;", port(d.io)));
            if (d.child != None)
                text(3, std::format("active |= {};", bit(d.child)));
        };
        std::vector<std::uint32_t> all, late;
        std::vector<std::string> waiting;
        for (std::uint32_t n = 0; n < body_->delays.size(); ++n) {
            all.push_back(n);
            waiting.push_back(countdown(n) + ".waiting");
            if (source_.links[body_->delays[n].link].delay == 1)
                late.push_back(n);
        }
        const auto each = [&](const std::vector<std::uint32_t>& delays, const auto& over) {
            for (const std::uint32_t n : delays) {
                text(2, std::format("if ({}) {{", over(n)));
                open(n);
                text(2, "}");
            }
            text(1, "}");
        };
        if (!late.empty()) {
            text(1, "if (late != 0) {");
            each(late, [&](std::uint32_t n) {
                return std::format("(late & {}) != 0 && due({}, {})", delay(n, "Bit"), countdown(n), delay(n, "Turns"));
            });
        }
        if (!all.empty()) {
            text(1, std::format("std::uint32_t waits = {};", any(waiting)));
            text(1, "if (waits != 0) {");
            text(2, "waits = 0;");
            each(all, [&](std::uint32_t n) { return std::format("turn({}, waits)", countdown(n)); });
        }
        text(1, "g.active = active;");
        text(1, std::format("return (active | g.waiting{}) != 0;", all.empty() ? "" : " | waits"));
    }

    // The instructions from pc_ to `end`, or to a `next`.
    void segment(int depth, std::uint32_t end) {
        for (; pc_ != end; ++pc_) {
            const BodyInstr& i = body_->code[pc_];
            switch (i.op) {
            case BodyOp::Begin:
            case BodyOp::Next:
                return;
            case BodyOp::Test:
                block(depth, std::format("{} != 0", port(i.a)), i.skip);
                break;
            case BodyOp::Out:
                out(depth, i);
                break;
            case BodyOp::Opened:
                block(depth, std::format("(opened & {}) != 0", opened(i.bit)), i.skip);
                break;
            case BodyOp::Want:
            case BodyOp::Wake:
                want(depth, i);
                break;
            case BodyOp::Input:  // its port says so
                break;
            case BodyOp::SelfOut:
                text(depth, std::format("{} = PortOn;", port(i.a)));
                break;
            case BodyOp::Late:
                text(depth, std::format("late |= {};", delay(i.a, "Bit")));
                break;
            case BodyOp::Long:
                text(depth, std::format("wait({}, {});", countdown(i.a), delay(i.a, "Turns")));
                break;
            }
        }
    }
    // A site hands its outputs over in `opened`, also where the body reads the ports of an ordinary call.
    void out(int depth, const BodyInstr& i) {
        if (bits_) {
            const std::vector<std::uint32_t>& outputs = source_.behaviors[body_->children.at(child_).behavior].outputs;
            if (const auto at = std::find(outputs.begin(), outputs.end(), i.a); at != outputs.end())
                return block(depth, std::format("(opened & {}) != 0", opened(static_cast<std::uint32_t>(at - outputs.begin()))), i.skip);
        }
        if (pc_ + 1 == i.skip)
            text(depth, std::format("{} = 0;", port(i.a)));
        block(depth, std::format("take({})", port(i.a)), i.skip);
    }
    void block(int depth, const std::string& condition, std::uint32_t end) {
        if (++pc_ != end) {
            text(depth, std::format("if ({}) {{", condition));
            segment(depth + 1, end);
            text(depth, "}");
        }
        pc_ = end - 1;
    }
    void want(int depth, const BodyInstr& i) {
        text(depth, std::format("{} = PortOn;", port(i.a)));
        text(depth, std::format("active |= {};", bit(i.bit)));
        if (i.op == BodyOp::Wake)
            return;
        text(depth, std::format("if (((first | queued) & {}) == 0) {{", bit(i.bit)));
        const std::uint32_t after = pc_ + 1;
        if (!body_->flat)
            text(depth + 1, std::format("queue_one(q, depth, priority, {0}::Child), queued |= {0}::Bit;", child_name(i.bit)));
        else if (after < body_->code.size() && body_->code[after].op == BodyOp::Next)
            text(depth + 1, std::format("goto {};", child_name(i.bit)));  // the last thing a segment queues comes next
        else
            text(depth + 1, std::format("q.child[depth++] = {0}::Child, queued |= {0}::Bit;", child_name(i.bit)));
        text(depth, "}");
    }

    const std::string& name_;
    const Compiled& script_;
    const Source& source_;
    const std::vector<Body>& bodies_;
    const Placement& placement_;
    const Names names_;
    std::string out_;
    std::uint32_t p_ = 0;                // the graph being printed
    const Body* body_ = nullptr;
    std::uint32_t pc_ = 0;
    std::uint32_t child_ = 0;            // whose segment is being printed
    bool bits_ = false;                  // its outputs are bits in `opened` although the body reads ports
};

class Key {
public:
    std::vector<std::uint32_t> words;

    void put(std::uint32_t v) { words.push_back(v); }
    void put(std::string_view s) {
        put(static_cast<std::uint32_t>(s.size()));
        for (const char c : s)
            put(static_cast<unsigned char>(c));
    }
    void put(program::Guid g) {
        put(g.d1);
        put(g.d2);
    }
    void put(const Place& p) {
        put(static_cast<std::uint32_t>(p.where));
        put(p.at);
        put(p.size);
    }
    void put(const SiteShape::Operand& o) {
        put(o.place);
        put(o.type);
        put(o.object_class);
        put(o.from_float ? 1u : 0u);
        put(o.copies);
    }
    template <typename T>
    void put(const std::vector<T>& list) {
        put(static_cast<std::uint32_t>(list.size()));
        for (const T& item : list)
            put(item);
    }
    void put(const SiteShape& s) {
        put(s.in);
        put(s.out);
        put(s.local);
        put(s.ports);
        put(s.target);
        put(s.target_class);
        put(s.manager);
        put(std::string_view(s.operation ? s.operation->function : ""));
        put(s.swapped ? 1u : 0u);
    }
};

}  // namespace

bool may_have_site(const Source::Function& function) {
    return row_of(function) != nullptr;
}

// A value without a place is asked of CK, and an operation behind it can do anything.
bool may_be_left_after(const Source& script, const Body::Child& child, const SiteShape* site) {
    const auto asks = [](const std::vector<SiteShape::Operand>& list) {
        return std::ranges::any_of(list, [](const SiteShape::Operand& o) { return o.place.where == Where::None; });
    };
    if (!site || !child.kernel)
        return true;
    const SiteRow& row = row_of(script.behaviors[child.behavior].function)->site;
    return row.at_rest || row.copies || asks(site->in) || asks(site->out) || asks(site->local) ||
           (site->target.where == Where::None && site->target_class != 0);
}

std::vector<std::uint32_t> key_of(const Compiled& script, const Placement& placement) {
    Key key;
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
        const SiteShape* const shape = site_of(script, placement, b);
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
    return key.words;
}

std::string key_digits(std::span<const std::uint32_t> key) {
    return std::format("{:016x}", codec::hash(key));
}

std::string code_symbol(std::string_view digits) {
    return std::format("reck2_code_{}", digits);
}

bool can_print(const Compiled& script) {
    const std::vector<Body>& bodies = script.code().bodies;
    return !bodies.empty() &&
           std::none_of(bodies.begin(), bodies.end(), [](const Body& b) { return b.refusal != Refusal::No || b.delays.size() > 64; });
}

std::string print_cpp(const std::string& name, const Compiled& script, const Placement& placement) {
    return can_print(script) ? Printer(name, script, placement).all() : std::string();
}

}  // namespace reck2::lean
