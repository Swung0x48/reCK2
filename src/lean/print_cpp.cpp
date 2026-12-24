#include "reck2/lean/print_cpp.hpp"

#include <algorithm>
#include <format>
#include <string_view>
#include <utility>

#include "reck2/lean/block_table.hpp"
#include "reck2/lean/body.hpp"
#include "reck2/lean/native.hpp"

namespace reck2::lean {

namespace {

using Where = Place::Where;

const BlockRow* row_of(const Source::Function& f) {
    const BlockRow* const row = f.host == 0 && f.name.empty() ? block_row(f.prototype, f.version) : nullptr;
    return row && row->kernel && row->site.function && row->wait != Wait::Called ? row : nullptr;
}

// A null shape where the block gets no site, whatever the host says.
const SiteShape* site_of(const Compiled& script, const Placement& placement, std::uint32_t behavior) {
    return may_have_site(script.source.behaviors[behavior].function) ? placement.site(behavior) : nullptr;
}

std::string bits(std::uint64_t mask) {
    return std::format("{:#x}ull", mask);
}
std::string bit(std::uint32_t n) {
    return bits(std::uint64_t{1} << n);
}
std::string guid(program::Guid g) {
    return std::format("CKGUID({:#x}, {:#x})", g.d1, g.d2);
}

class Printer {
public:
    Printer(const std::string& name, const Compiled& script, const Placement& placement)
        : name_(name), script_(script), source_(script.source), bodies_(script.code.bodies), placement_(placement) {}

    std::string all() {
        out_ = std::format("// Printed by src/lean/print_cpp.cpp; not to be edited.\nnamespace script_{} {{\nusing namespace reck2::lean::native;\n", name_);
        std::string fill;
        for (std::uint32_t b = 0; b < source_.behaviors.size(); ++b)
            if (const SiteShape* const shape = site_of(script_, placement_, b)) {
                const BlockRow& row = *row_of(source_.behaviors[b].function);
                site(b, row, *shape);
                if (row.site.fill)
                    fill += std::format("    RECK2_FILL(site_{}, {})\n", b, row.site.fill);
            }
        // A child graph has a higher number than the graph it is in.
        for (std::uint32_t p = static_cast<std::uint32_t>(bodies_.size()); p-- > 0;)
            graph(p);
        out_ += std::format("inline void prepare() {{\n{}}}\nconstexpr std::uint32_t Key[] = {{", fill);
        const std::vector<std::uint32_t> key = key_of(script_, placement_);
        for (std::size_t i = 0; i < key.size(); ++i)
            out_ += std::format("{}{},", i % 24 == 0 ? "\n" : "", key[i]);
        out_ += "\n};\nconstexpr Module module = {Key, graph_0, prepare};\n}\n";
        return std::move(out_);
    }

private:
    void text(int depth, const std::string& line) { out_ += std::string(static_cast<std::size_t>(depth) * 4, ' ') + line + "\n"; }

    // --- Sites.

    static std::string address(const Place& p) {
        switch (p.where) {
        case Where::None: break;
        case Where::State: return std::format("s + {}", p.at);
        case Where::Ref: return std::format("static_cast<std::byte*>(ref[{}])", p.at);
        }
        return "nullptr";
    }
    // A function of a constant number: a switch folds where a table does not.
    template <typename T, typename F>
    void choice(const char* head, const std::vector<T>& list, const char* otherwise, const F& one) {
        out_ += std::format("RECK2_INLINE {} {{\n    switch (i) {{\n", head);
        for (std::size_t i = 0; i < list.size(); ++i)
            if (const std::string answer = one(list[i]); answer != otherwise)
                out_ += std::format("    case {}: {}\n", i, answer);
        out_ += std::format("    default: {}\n    }}\n}}\n", otherwise);
    }
    void site(std::uint32_t b, const BlockRow& row, const SiteShape& shape) {
        using Operand = SiteShape::Operand;
        out_ += std::format("namespace site_{} {{\nusing State = std::byte*;\nusing Refs = void* const*;\n", b);
        out_ += std::format("inline constexpr int Inputs = {}, Outputs = {}, Ports = {}, Locals = {};\n", shape.in.size(), shape.out.size(),
                            shape.ports.size(), shape.local.size());
        const auto places = [&](const char* what, const std::vector<Operand>& list) {
            choice(std::format("std::byte* {}_at([[maybe_unused]] State s, [[maybe_unused]] Refs ref, int i)", what).c_str(), list, "return nullptr;",
                   [](const Operand& o) { return std::format("return {};", address(o.place)); });
            choice(std::format("constexpr int {}_size(int i)", what).c_str(), list, "return 0;",
                   [](const Operand& o) { return std::format("return {};", o.place.size); });
        };
        const auto types = [&](const char* what, const std::vector<Operand>& list) {
            choice(std::format("CKGUID {}_type(int i)", what).c_str(), list, "return CKGUID(0, 0);",
                   [](const Operand& o) { return std::format("return {};", guid(o.type)); });
        };
        places("in", shape.in);
        types("in", shape.in);
        choice("constexpr bool in_from_float(int i)", shape.in, "return false;",
               [](const Operand& o) { return std::format("return {};", o.from_float); });
        places("out", shape.out);
        types("out", shape.out);
        choice("constexpr CK_CLASSID out_class(int i)", shape.out, "return 0;",
               [](const Operand& o) { return std::format("return {};", o.object_class); });
        choice("void send([[maybe_unused]] State s, [[maybe_unused]] Refs ref, int i)", shape.out, "return;", [](const Operand& o) {
            std::string t;
            for (const Place& to : o.copies)
                t += std::format("std::memcpy({}, {}, {}); ", address(to), address(o.place), to.size);
            return t + "return;";
        });
        places("local", shape.local);
        places("target", {{shape.target, {}, 0, false, {}}});
        out_ += std::format("inline constexpr CK_CLASSID TargetClass = {};\n", shape.target_class);
        choice("std::uint32_t& port([[maybe_unused]] State s, int i)", shape.ports, "RECK2_NOWHERE;",
               [](std::uint32_t at) { return std::format("return at<std::uint32_t>(s, {});", at); });
        const bool manager = row.site.manager != program::Guid{};
        out_ += std::format("RECK2_INLINE void* manager([[maybe_unused]] Refs ref) {{ return {}; }}\n",
                            manager ? std::format("ref[{}]", shape.manager) : "nullptr");
        out_ += std::format("inline constexpr int Operation[2] = {{0, {}}};\n", shape.swapped ? 1 : 0);
        out_ += "#include \"reck2/blocks/site_view.inc\"\n";
        if (row.site.manager_class)
            out_ += std::format("RECK2_SITE_MANAGER({})\n", row.site.manager_class);
        if (shape.operation)
            out_ += std::format("#include \"operations/{0}.inc\"\nRECK2_SITE_OPERATION({0})\n", shape.operation->function);
        // Declared inline before its source defines it: MSVC follows no request at the call (forceinline_calls) here.
        out_ += std::format("RECK2_INLINE int {0}(const CKBehaviorContext&);\n#include \"{1}\"\nRECK2_SITE({0})\n}}\n", row.site.function, row.kernel);
    }

    // --- Graphs.

    std::string port(std::uint32_t io) const { return std::format("at<std::uint32_t>(s, {})", placement_.port(io)); }
    std::string countdown(std::uint32_t link) const { return std::format("at<std::int16_t>(s, {})", placement_.countdown(link)); }

    void graph(std::uint32_t p) {
        p_ = p;
        body_ = &bodies_[p];
        text(0, std::format("inline bool graph_{}(const Frame& f) {{", p));
        text(1, "std::byte* const s = f.s;");
        text(1, "[[maybe_unused]] Header& h = at<Header>(s, 0);");
        text(1, std::format("Graph& g = at<Graph>(s, {});", placement_.graph(p)));
        text(1, std::format("Queue& q = at<Queue>(s, {});", placement_.queue(p)));
        text(1, "std::uint64_t active = g.active, first = 0, queued = 0, late = 0;");
        text(1, "[[maybe_unused]] std::uint64_t opened = 0;");
        text(1, "std::uint32_t depth = 0;");
        text(1, "std::int32_t calls = 0;");
        if (!body_->flat) {
            std::string list;
            for (const Body::Child& c : body_->children)
                list += std::format("{}, ", c.priority);
            text(1, std::format("static constexpr std::int32_t priority[] = {{{}}};", list));
        }
        if (!body_->inputs.empty()) {
            text(1, "if (g.input) {");
            text(2, "g.input = 0;");
            pc_ = body_->scan;
            segment(2, body_->begin);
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
        for (std::size_t n = 0; n < body_->children.size(); ++n)
            text(1, std::format("case {}: goto child_{};", n, n));
        text(1, "default: RECK2_NOWHERE;");
        text(1, "}");
        for (std::size_t n = 0; n < body_->children.size(); ++n)
            child(static_cast<std::uint32_t>(n));
        tail();
        text(0, "}");
    }

    void child(std::uint32_t n) {
        const Body::Child& c = body_->children[n];
        const SiteShape* const shape = c.procedure == None ? site_of(script_, placement_, c.behavior) : nullptr;
        const auto again = [&](const std::string& condition) {
            text(1, std::format("active = {} ? active | {} : active & ~{};", condition, bit(n), bit(n)));
        };
        const auto run_site = [&] {
            text(1, std::format("RECK2_VISITED(f, {});", c.behavior));
            text(1, "h.opened = 0;");
            again(std::format("site_{}::site(f, {}, opened)", c.behavior, c.behavior));
        };
        text(0, std::format("child_{}:", n));
        text(1, "if (calls++ > f.limit)");
        text(2, std::format("f.host->never_ends({});", p_));
        text(1, "save(g, q, active, first, queued, depth, late);");
        site_opened_ = shape && !c.kernel ? c.behavior : None;
        if (c.procedure != None) {
            text(1, std::format("RECK2_VISITED(f, {});", c.behavior));
            again(std::format("graph_{}(f)", c.procedure));
        } else {
            text(1, std::format("h.at = {};", c.behavior));
            if (shape && row_of(source_.behaviors[c.behavior].function)->site.at_rest) {
                text(1, std::format("if ({}) {{", at_rest(*shape)));
                run_site();
                text(1, "} else {");
                again(std::format("f.host->call({})", c.behavior));
                text(1, std::format("opened = {};", taken(c.behavior)));
                text(1, "}");
            } else if (shape) {
                run_site();
            } else if (c.kernel) {
                text(1, "{");
                text(2, "bool more;");
                text(2, std::format("opened = f.host->kernel({}, more);", c.behavior));
                again("more");
                text(1, "}");
            } else {
                again(std::format("f.host->call({})", c.behavior));
            }
        }
        // A site of a block that touches its own part of the script only changes nobody's structure.
        if (!shape || !c.kernel) {
            text(1, "if (h.changed != 0) [[unlikely]] {");
            text(2, "save(g, q, active, first, queued, depth, late);");
            text(2, std::format("return f.host->left({}, {}, {});", p_, n, shape || c.kernel ? "opened" : "0"));
            text(1, "}");
        }
        pc_ = c.segment;
        segment(1, None);
        text(1, "goto next;");
    }

    // No input is on.
    static std::string at_rest(const SiteShape& shape) {
        std::string ports;
        for (const std::uint32_t at : shape.ports)
            ports += std::format("{}at<std::uint32_t>(s, {})", ports.empty() ? "" : " | ", at);
        return "(" + ports + ") == 0";
    }
    // What an ordinary call opened, as a site hands it over.
    std::string taken(std::uint32_t behavior) const {
        std::string bits;
        const std::vector<std::uint32_t>& outputs = source_.behaviors[behavior].outputs;
        for (std::uint32_t i = 0; i < outputs.size(); ++i)
            bits += (i == 0 ? "" : " | ") + std::format("(take({}) ? {} : 0)", port(outputs[i]), bit(i));
        return bits;
    }

    // CheckBehaviorActivity. A link with a delay of 1 is due in the Execute that fired it.
    void tail() {
        text(0, "tail:");
        const auto open = [&](std::uint32_t n) {
            const Body::Delay& d = body_->delays[n];
            if (d.io != None)
                text(3, std::format("{} = PortOn;", port(d.io)));
            if (d.child != None)
                text(3, std::format("active |= {};", bit(d.child)));
            if (d.input)
                input(3, d.child);
        };
        const auto each = [&](bool one, const char* some, const auto& condition) {
            const auto is = [&](const Body::Delay& d) { return (source_.links[d.link].delay == 1) == one; };
            if (std::none_of(body_->delays.begin(), body_->delays.end(), is))
                return;
            text(1, std::format("if ({} != 0) {{", some));
            for (std::uint32_t n = 0; n < body_->delays.size(); ++n)
                if (is(body_->delays[n])) {
                    text(2, std::format("if ({}) {{", condition(n)));
                    open(n);
                    text(2, "}");
                }
            text(1, "}");
        };
        each(true, "late", [&](std::uint32_t n) { return std::format("(late & {}) != 0", bit(n)); });
        // One whose countdown a host took over with a turn left counts down here too, whatever its delay.
        if (!body_->delays.empty()) {
            text(1, "if (g.delayed != 0) {");
            for (std::uint32_t n = 0; n < body_->delays.size(); ++n) {
                text(2, std::format("if (turn(g, {}, {})) {{", countdown(body_->delays[n].link), bit(n)));
                open(n);
                text(2, "}");
            }
            text(1, "}");
        }
        text(1, "g.active = active;");
        text(1, "return (active | g.waiting | g.delayed) != 0;");
    }

    void input(int depth, std::uint32_t child) {
        text(depth, std::format("at<Graph>(s, {}).input = 1;", placement_.graph(body_->children[child].procedure)));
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
                block(depth, std::format("(opened & {}) != 0", bit(i.bit)), i.skip);
                break;
            case BodyOp::Want:
            case BodyOp::Wake:
                want(depth, i);
                break;
            case BodyOp::Input:
                input(depth, i.bit);
                break;
            case BodyOp::SelfOut:
                text(depth, std::format("{} = PortOn;", port(i.a)));
                break;
            case BodyOp::Late:
                text(depth, std::format("late |= {};", bit(i.a)));
                break;
            case BodyOp::Long: {
                const std::uint32_t link = body_->delays[i.a].link;
                text(depth, std::format("wait(g, {}, {}, {});", countdown(link), bit(i.a), source_.links[link].delay));
                break;
            }
            }
        }
    }
    // A site hands its outputs over in `opened`, also where the body reads the ports of an ordinary call.
    void out(int depth, const BodyInstr& i) {
        if (site_opened_ != None) {
            const std::vector<std::uint32_t>& outputs = source_.behaviors[site_opened_].outputs;
            if (const auto at = std::find(outputs.begin(), outputs.end(), i.a); at != outputs.end())
                return block(depth, std::format("(opened & {}) != 0", bit(static_cast<std::uint32_t>(at - outputs.begin()))), i.skip);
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
            text(depth + 1, std::format("queue_one(q, depth, priority, {}), queued |= {};", i.bit, bit(i.bit)));
        else if (after < body_->code.size() && body_->code[after].op == BodyOp::Next)
            text(depth + 1, std::format("goto child_{};", i.bit));  // the last thing a segment queues comes next
        else
            text(depth + 1, std::format("q.child[depth++] = {}, queued |= {};", i.bit, bit(i.bit)));
        text(depth, "}");
    }

    const std::string& name_;
    const Compiled& script_;
    const Source& source_;
    const std::vector<Body>& bodies_;
    const Placement& placement_;
    std::string out_;
    std::uint32_t p_ = 0;                // the graph being printed
    const Body* body_ = nullptr;
    std::uint32_t pc_ = 0;
    std::uint32_t site_opened_ = None;  // the behaviour whose outputs are bits although its body reads ports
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

std::vector<std::uint32_t> key_of(const Compiled& script, const Placement& placement) {
    Key key;
    const Source& source = script.source;
    key.put(static_cast<std::uint32_t>(source.behaviors.size()));
    for (std::uint32_t b = 0; b < source.behaviors.size(); ++b) {
        const Source::Behavior& behavior = source.behaviors[b];
        key.put(behavior.graph ? 1u : 0u);
        key.put(static_cast<std::uint32_t>(behavior.priority));
        key.put(behavior.function.prototype);
        key.put(behavior.function.version);
        key.put(std::string_view(behavior.function.name));
        key.put(behavior.function.host);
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
    for (std::uint32_t p = 0; p < script.code.bodies.size(); ++p) {
        key.put(placement.graph(p));
        key.put(placement.queue(p));
    }
    key.put(source.options.kernels ? 1u : 0u);
    return key.words;
}

std::string print_cpp(const std::string& name, const Compiled& script, const Placement& placement) {
    const std::vector<Body>& bodies = script.code.bodies;
    if (bodies.empty() ||
        std::any_of(bodies.begin(), bodies.end(), [](const Body& b) { return b.refusal != Refusal::No || b.delays.size() > 64; }))
        return {};
    return Printer(name, script, placement).all();
}

}  // namespace reck2::lean
