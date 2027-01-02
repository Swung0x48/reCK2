#include "steps.hpp"

#include <format>

#include "reck2/lean/block_table.hpp"

namespace reck2::lean {

const std::vector<StepRow>& step_table() {
    using enum Arg::What;
    static const std::vector<StepRow> table = {
        {"test", "at<std::uint32_t>(s, $0) != 0", {Port}},
        {"take", "take(own_state<std::uint32_t>(s, $0))", {Port}},
        {"opened", "(opened & $0) != 0", {Opened}},
        {"not_queued", "((first | queued) & $0) == 0", {Bit}},
        {"late_any", "late != 0", {}},
        {"due", "(late & $0) != 0 && due(own_state<Countdown>(s, $1), $2)", {Delay, Countdown, Turns}},
        {"waits_any", "waits != 0", {}},
        {"turn", "turn(own_state<Countdown>(s, $0), waits)", {Countdown}},
        {"set", "own_state<std::uint32_t>(s, $0) = PortOn;", {Port}},
        {"clear", "own_state<std::uint32_t>(s, $0) = 0;", {Port}},
        {"active", "active |= $0;", {Bit}},
        {"late", "late |= $0;", {Delay}},
        {"wait", "wait(own_state<Countdown>(s, $0), $1);", {Countdown, Turns}},
        {"queue", "q.child[depth++] = $0, queued |= $1;", {Child, Bit}},
        {"queue_sorted", "queue_one(q, depth, priority, $0), queued |= $1;", {Child, Bit}},
        {"first", "first = active;", {}},
        {"queue_all", "queue_all(q, first, queued, depth);", {}},
        {"no_waits", "waits = 0;", {}},
        {"enter",
         "save(g, q, active, first, queued, depth, late, calls);\n"
         "if (calls++ > f.limit) [[unlikely]]\n"
         "    return never_ends(f, q, Procedure, $0);",
         {Child}},
        {"finish", "g.active = active;\nreturn (active | g.waiting) != 0;", {}},
        {"finish_waits", "g.active = active;\nreturn (active | g.waiting | waits) != 0;", {}},
    };
    return table;
}

std::string filled(std::string_view text, std::span<const std::string> constants) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i)
        if (text[i] == '$')
            out += constants[static_cast<std::size_t>(text[++i] - '0')];
        else
            out += text[i];
    return out;
}
std::string filled(std::string_view text, std::initializer_list<std::string> constants) {
    return filled(text, std::span(constants.begin(), constants.size()));
}

namespace {

std::string joined(std::size_t count, const auto& one) {
    std::string out;
    for (std::size_t i = 0; i < count; ++i)
        out += (i == 0 ? "" : " | ") + one(i);
    return out;
}

}  // namespace

std::string child_text(const ChildCall& call, const std::string& name) {
    using By = ChildCall::By;
    const std::string visited = std::format("RECK2_VISITED(f, {}::Number);\n", name);
    const std::string site = visited + std::format("again = {0}::site(f, {0}::Number, opened);\n", name);
    const std::string ordinary = std::format("again = f.host->call({}::Number);\n", name);
    const std::string at = std::format("h.at = {}::Number;\n", name);
    std::string out;
    if (call.by == By::Graph) {
        out = visited + std::format("again = {}::run(f);\n", name);
    } else if (call.by == By::Site && call.at_rest) {
        // What an ordinary call opened is handed over as a site does it.
        const std::string on = joined(call.inputs, [&](std::size_t i) { return std::format("at<std::uint32_t>(s, {}::In_{})", name, i); });
        const std::string taken = joined(call.outputs, [&](std::size_t i) {
            return std::format("(take(own_state<std::uint32_t>(s, {0}::Out_{1})) ? {0}::Opened_{1} : 0)", name, i);
        });
        out = at + "h.opened = 0;\n" + std::format("if (({}) == 0) {{\n", on) + site + "} else {\n" + ordinary +
              std::format("h.opened = opened = {};\n}}\n", taken);
    } else if (call.by == By::Site) {
        out = at + "h.opened = 0;\n" + site;
    } else if (call.by == By::Kernel) {
        out = at + std::format("{{\n    bool more;\n    opened = f.host->kernel({}::Number, more);\n    again = more;\n}}\n", name);
    } else {
        out = at + ordinary;
    }
    if (call.asked)
        out += std::format("if (h.changed != 0) [[unlikely]]\n    return f.host->left(Procedure, {}::Child, {}, again);\n", name,
                           call.by == By::Site ? "h.opened" : call.by == By::Kernel ? "opened" : "0");
    return out + std::format("active = again ? active | {0}::Bit : active & ~{0}::Bit;", name);
}

const BlockRow* site_row(const Source::Function& f) {
    const BlockRow* const row = f.host == 0 ? block_row(f.prototype, f.version) : nullptr;
    const bool known = row && (f.name.empty() || (row->stand_in && f.name == row->stand_in));
    return known && row->kernel && row->site.function && row->wait != Wait::Called ? row : nullptr;
}

const SiteShape* site_of(const Source& source, const Placement& placement, std::uint32_t behavior) {
    return may_have_site(source.behaviors[behavior].function) ? placement.site(behavior) : nullptr;
}

ChildCall call_of(const Source& source, const Body::Child& child, const SiteShape* site) {
    using By = ChildCall::By;
    ChildCall call{child.procedure != None ? By::Graph : site ? By::Site : child.kernel ? By::Kernel : By::Call, false,
                   may_be_left_after(source, child, site), 0, 0};
    const Source::Behavior& behavior = source.behaviors[child.behavior];
    if (call.by == By::Site && site_row(behavior.function)->site.at_rest) {
        call.at_rest = true;
        call.inputs = site->ports.size();
        call.outputs = behavior.outputs.size();
    }
    return call;
}

}  // namespace reck2::lean
