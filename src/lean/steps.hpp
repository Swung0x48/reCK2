#pragma once

// What a graph's native code is made of: the C++ of each step, and the walk over a body that says which come in which
// order. The printer (print_cpp.cpp) fills the texts with the names of its constants. The stencils of the code that is put
// together at run time are the same texts with holes in the names' places (stencil_source.cpp), and which stencil comes
// where is the same walk again (operations.cpp). So a step is written once.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "reck2/lean/body.hpp"
#include "reck2/lean/print_cpp.hpp"

namespace reck2::lean {

// A constant that a step's text has in the place of $0, $1 and so on.
struct Arg {
    enum class What : std::uint8_t {
        Port,       // an IO: the offset of its word
        Child,      // a child's number in its graph,
        Bit,        // and that as a bit
        Opened,     // an output's number, as a bit
        Countdown,  // a delay of the body: the offset of its link's countdown,
        Turns,      // how many it waits,
        Delay,      // and its number, as a bit
    };
    What what;
    std::uint32_t n;

    static constexpr bool is_bit(What what) { return what == What::Bit || what == What::Opened || what == What::Delay; }
};

enum class Step : std::uint8_t {
    // Conditions: what is inside runs if they hold.
    Test,
    Take,
    Opened,
    NotQueued,
    LateAny,
    Due,
    WaitsAny,
    Turn,
    // Statements.
    Set,
    Clear,
    Active,
    Late,
    Wait,
    Queue,
    QueueSorted,
    First,
    QueueAll,
    NoWaits,
    Enter,
    // The last ones of a graph.
    Finish,
    FinishWaits,
};
struct StepRow {
    const char* name;
    const char* text;
    std::vector<Arg::What> args;
};
const std::vector<StepRow>& step_table();  // by Step
constexpr bool is_condition(Step step) { return step <= Step::Turn; }
constexpr bool is_last(Step step) { return step >= Step::Finish; }

// Steps that are more than a text with constants.
inline constexpr std::string_view BeginText =  // the variables of a graph's Execute
    "const std::byte* const s = f.s;\n"
    "[[maybe_unused]] Header& h = at<Header>(f.scratch, HeaderAt);\n"
    "Graph& g = own_state<Graph>(s, GraphAt);\n"
    "Queue& q = at<Queue>(f.scratch, QueueAt);\n"
    "std::uint64_t active = g.active, first = 0, queued = 0, late = 0;\n"
    "[[maybe_unused]] std::uint64_t opened = 0;\n"
    "[[maybe_unused]] bool again = false;\n"
    "std::uint32_t depth = 0;\n"
    "std::int32_t calls = 0;";
inline constexpr std::string_view NextText =  // which child; $0: none is left, $1: the type of a mask
    "std::uint32_t child;\n"
    "if (depth != 0) {\n"
    "    child = q.child[--depth];\n"
    "    queued &= ~($1{1} << child);\n"
    "} else if (first != 0) {\n"
    "    child = static_cast<std::uint32_t>(std::countr_zero(first));\n"
    "    first &= first - 1;\n"
    "} else {\n"
    "    $0\n"
    "}";
inline constexpr std::string_view WaitingText = "at<Countdown>(s, $0).waiting";  // a delay's part of `waits`

// The text with its constants.
std::string filled(std::string_view text, std::initializer_list<std::string> constants);
std::string filled(std::string_view text, std::span<const std::string> constants);

// How a child runs.
struct ChildCall {
    enum class By : std::uint8_t { Graph, Site, Kernel, Call };
    By by = By::Call;
    bool at_rest = false;  // a site that runs only while no input is on (SiteRow::at_rest)
    bool asked = true;     // whether it is asked after it if the code is to be left (may_be_left_after)
    std::size_t inputs = 0, outputs = 0;  // with at_rest
};
// From the call to what it leaves in `active`; `name`: the namespace of the child's constants.
std::string child_text(const ChildCall& call, const std::string& name);

// The table's row of a block of this kind, if that can have a site; else null.
const BlockRow* site_row(const Source::Function& function);
// The shape of a block's site; null where it gets none, whatever the host says.
const SiteShape* site_of(const Source& source, const Placement& placement, std::uint32_t behavior);
ChildCall call_of(const Source& source, const Body::Child& child, const SiteShape* site);

// Goes over the bodies of a script, a graph at a time, and calls of the class Out derived from it, in the order of the
// code (a `when` calls `inside` for what stands in it):
//   begin(), end()                       of the graph
//   step(Step, args)                     a statement
//   when(Step, args, inside)             a condition
//   when_any(inputs, inside)             one of these ports is on
//   next()                               here the next child is chosen
//   child(n)                             here child n begins; go_child(n), go_next(): it goes on there
//   call(n, ChildCall)                   the child's call
//   tail()                               here it goes on when no child is left
//   waits(delays)                        `waits`: whether one of them counts
template <typename Out>
class GraphWalk {
protected:
    GraphWalk(const Compiled& script, const Placement& placement)
        : script_(script), source_(script.source), bodies_(script.code().bodies), placement_(placement) {}

    void graph(std::uint32_t p) {
        p_ = p;
        body_ = &bodies_[p];
        child_ = 0;
        bits_ = false;  // the scan of its inputs comes before any child's segment
        out().begin();
        if (!body_->inputs.empty()) {
            const auto scan = [&] {
                pc_ = body_->scan;
                segment(body_->begin);
            };
            if (body_->inputs.size() > 1)  // else the scan is that very test
                out().when_any(body_->inputs, scan);
            else
                scan();
        }
        out().step(Step::First, {});
        if (!body_->flat)
            out().step(Step::QueueAll, {});
        out().next();
        for (std::uint32_t n = 0; n < body_->children.size(); ++n)
            child(n);
        tail();
        out().end();
    }

    const Compiled& script_;
    const Source& source_;
    const std::vector<Body>& bodies_;
    const Placement& placement_;
    std::uint32_t p_ = 0;  // the graph the walk is in
    const Body* body_ = nullptr;

private:
    using What = Arg::What;

    Out& out() { return static_cast<Out&>(*this); }

    void child(std::uint32_t n) {
        const Body::Child& c = body_->children[n];
        const SiteShape* const shape = c.procedure == None ? site_of(source_, placement_, c.behavior) : nullptr;
        out().child(n);
        out().step(Step::Enter, {{What::Child, n}});
        child_ = n;
        bits_ = shape && !c.kernel;
        out().call(n, call_of(source_, c, shape));
        pc_ = c.segment;
        segment(None);
        out().go_next();
    }

    // CheckBehaviorActivity. A link with a delay of 1 is due in the Execute that fired it, unless its countdown says more.
    void tail() {
        out().tail();
        const auto open = [&](std::uint32_t n) {
            const Body::Delay& d = body_->delays[n];
            if (d.io != None)
                out().step(Step::Set, {{What::Port, d.io}});
            if (d.child != None)
                out().step(Step::Active, {{What::Bit, d.child}});
        };
        std::vector<std::uint32_t> all, late;
        for (std::uint32_t n = 0; n < body_->delays.size(); ++n) {
            all.push_back(n);
            if (source_.links[body_->delays[n].link].delay == 1)
                late.push_back(n);
        }
        if (!late.empty())
            out().when(Step::LateAny, {}, [&] {
                for (const std::uint32_t n : late)
                    out().when(Step::Due, {{What::Delay, n}, {What::Countdown, n}, {What::Turns, n}}, [&] { open(n); });
            });
        if (!all.empty()) {
            out().waits(all);
            out().when(Step::WaitsAny, {}, [&] {
                out().step(Step::NoWaits, {});
                for (const std::uint32_t n : all)
                    out().when(Step::Turn, {{What::Countdown, n}}, [&] { open(n); });
            });
        }
        out().step(all.empty() ? Step::Finish : Step::FinishWaits, {});
    }

    // The instructions from pc_ to `end`, or to a `next`.
    void segment(std::uint32_t end) {
        for (; pc_ != end; ++pc_) {
            const BodyInstr& i = body_->code[pc_];
            switch (i.op) {
            case BodyOp::Begin:
            case BodyOp::Next:
                return;
            case BodyOp::Test:
                block(Step::Test, {What::Port, i.a}, i.skip);
                break;
            case BodyOp::Out:
                output(i);
                break;
            case BodyOp::Opened:
                block(Step::Opened, {What::Opened, i.bit}, i.skip);
                break;
            case BodyOp::Want:
            case BodyOp::Wake:
                want(i);
                break;
            case BodyOp::Input:  // its port says so
                break;
            case BodyOp::SelfOut:
                out().step(Step::Set, {{What::Port, i.a}});
                break;
            case BodyOp::Late:
                out().step(Step::Late, {{What::Delay, i.a}});
                break;
            case BodyOp::Long:
                out().step(Step::Wait, {{What::Countdown, i.a}, {What::Turns, i.a}});
                break;
            }
        }
    }
    // A site hands its outputs over in `opened`, also where the body reads the ports of an ordinary call.
    void output(const BodyInstr& i) {
        if (bits_) {
            const std::vector<std::uint32_t>& outputs = source_.behaviors[body_->children.at(child_).behavior].outputs;
            if (const auto at = std::ranges::find(outputs, i.a); at != outputs.end())
                return block(Step::Opened, {What::Opened, static_cast<std::uint32_t>(at - outputs.begin())}, i.skip);
        }
        if (pc_ + 1 == i.skip)
            out().step(Step::Clear, {{What::Port, i.a}});
        block(Step::Take, {What::Port, i.a}, i.skip);
    }
    void block(Step condition, Arg arg, std::uint32_t end) {
        if (++pc_ != end)
            out().when(condition, {arg}, [&] { segment(end); });
        pc_ = end - 1;
    }
    void want(const BodyInstr& i) {
        out().step(Step::Set, {{What::Port, i.a}});
        out().step(Step::Active, {{What::Bit, i.bit}});
        if (i.op == BodyOp::Wake)
            return;
        out().when(Step::NotQueued, {{What::Bit, i.bit}}, [&] {
            const std::uint32_t after = pc_ + 1;
            if (!body_->flat)
                out().step(Step::QueueSorted, {{What::Child, i.bit}, {What::Bit, i.bit}});
            else if (after < body_->code.size() && body_->code[after].op == BodyOp::Next)
                out().go_child(i.bit);  // the last thing a segment queues comes next
            else
                out().step(Step::Queue, {{What::Child, i.bit}, {What::Bit, i.bit}});
        });
    }

    std::uint32_t pc_ = 0;
    std::uint32_t child_ = 0;  // whose segment it is in
    bool bits_ = false;        // its outputs are bits in `opened` although the body reads ports
};

}  // namespace reck2::lean
