#include <cstdint>
#include <vector>

#include "reck2/program/flags.hpp"
#include "reck2/program/program.hpp"
#include "test.hpp"

using namespace reck2::program;

namespace {

constexpr Guid Float{0x47884c3f, 0x432c2c20};
constexpr Guid OpGuid{0x1a2b3c4d, 0x00000001};
constexpr Guid TestGuid{0x1a2b3c4d, 0x00000002};
constexpr Guid AddGuid{0x5e6f7081, 0x00000003};

// The graph of the example in graph-bytecode.md section 5, plus what the
// example leaves out: an operation feeding a block input, a shared input, and
// a destination.
//
//   graph "Timer": in "In", out "Out", input param "limit", local "verifyTime"
//     block "Op":   pin0 <- verifyTime, pin1 <- operation output, pout -> verifyTime
//     block "Test": pin0 <- Op.pout, pin1 shares "limit", outs "True", "False"
//     link In -> Op.in0 (delay 0), link Test.False -> Op.in0 (delay 1)
struct Example {
    Module m;
    BehaviorId timer, op, test;
    IoId timer_in, timer_out, op_in, op_out, test_in, test_true, test_false;
    ParamInId limit, op_pin0, op_pin1, test_pin0, test_pin1;
    ParamId verify_time, op_pout;
    OperationId add;
    LinkId first, loop;

    Example() {
        timer = m.add_graph({}, "Timer");
        timer_in = m.add_input(timer, "In");
        timer_out = m.add_output(timer, "Out");
        limit = m.add_input_param(timer, Float, "limit");
        verify_time = m.add_local_param(timer, Float, "verifyTime");

        op = m.add_block(timer, m.add_prototype(OpGuid, 1), "Op");
        op_in = m.add_input(op, "In");
        op_out = m.add_output(op, "Out");
        op_pin0 = m.add_input_param(op, Float, "A");
        op_pin1 = m.add_input_param(op, Float, "B");
        op_pout = m.add_output_param(op, Float, "Result");

        test = m.add_block(timer, m.add_prototype(TestGuid, 1), "Test");
        test_in = m.add_input(test, "In");
        test_true = m.add_output(test, "True");
        test_false = m.add_output(test, "False");
        test_pin0 = m.add_input_param(test, Float, "A");
        test_pin1 = m.add_input_param(test, Float, "B");

        add = m.add_operation(timer, AddGuid, Float, Float, Float);

        m.set_direct_source(op_pin0, verify_time);
        m.set_direct_source(op_pin1, m.operation(add)->out);
        m.add_destination(op_pout, verify_time);
        m.set_direct_source(test_pin0, op_pout);
        m.share_source(test_pin1, limit);

        first = m.add_link(timer, timer_in, op_in, 0);
        loop = m.add_link(timer, test_false, op_in, 1);
    }
};

}  // namespace

int main() {
    reck2::test::Suite suite;

    suite.run("the section 5 graph reads back with its lists in order", [](reck2::test::Suite& t) {
        const Example e;
        const Module& m = e.m;

        const Behavior* timer = m.behavior(e.timer);
        if (!RECK2_CHECK(t, timer != nullptr))
            return;
        RECK2_CHECK(t, timer->kind == BehaviorKind::Graph);
        RECK2_CHECK(t, !timer->parent);
        RECK2_CHECK(t, (timer->children == std::vector<BehaviorId>{e.op, e.test}));
        RECK2_CHECK(t, (timer->links == std::vector<LinkId>{e.first, e.loop}));
        RECK2_CHECK(t, (timer->operations == std::vector<OperationId>{e.add}));
        RECK2_CHECK(t, (timer->inputs == std::vector<IoId>{e.timer_in}));
        RECK2_CHECK(t, (timer->outputs == std::vector<IoId>{e.timer_out}));
        RECK2_CHECK(t, (timer->local_params == std::vector<ParamId>{e.verify_time}));

        const Behavior* test = m.behavior(e.test);
        RECK2_CHECK(t, test->kind == BehaviorKind::Function);
        RECK2_CHECK(t, test->parent == e.timer);
        RECK2_CHECK(t, m.prototype(test->prototype)->guid == TestGuid);
        RECK2_CHECK(t, (test->outputs == std::vector<IoId>{e.test_true, e.test_false}));
        RECK2_CHECK(t, (test->input_params == std::vector<ParamInId>{e.test_pin0, e.test_pin1}));
        RECK2_CHECK(t, (test->flags & behavior_flags::UseFunction) != 0);

        // Links: the ends, and each start IO's own list of outgoing links.
        RECK2_CHECK(t, m.link(e.loop)->start == e.test_false);
        RECK2_CHECK(t, m.link(e.loop)->end == e.op_in);
        RECK2_CHECK(t, m.link(e.first)->initial_delay == 0);
        RECK2_CHECK(t, (m.io(e.timer_in)->links == std::vector<LinkId>{e.first}));
        RECK2_CHECK(t, (m.io(e.test_false)->links == std::vector<LinkId>{e.loop}));
        RECK2_CHECK(t, m.io(e.op_in)->links.empty());
        RECK2_CHECK(t, m.io(e.op_in)->is_input() && !m.io(e.op_in)->is_output());
        RECK2_CHECK(t, m.io(e.test_false)->is_output());

        // Sources and destinations.
        RECK2_CHECK(t, m.as_param(m.param_in(e.op_pin0)->source) == e.verify_time);
        RECK2_CHECK(t, !m.param_in(e.op_pin0)->is_shared());
        RECK2_CHECK(t, m.param_in(e.test_pin1)->is_shared());
        RECK2_CHECK(t, m.as_param_in(m.param_in(e.test_pin1)->source) == e.limit);
        RECK2_CHECK(t, (m.param(e.op_pout)->destinations == std::vector<ParamId>{e.verify_time}));
        RECK2_CHECK(t, m.param(e.verify_time)->cls == ParamClass::Local);
        RECK2_CHECK(t, m.as_behavior(m.param(e.verify_time)->owner) == e.timer);
    });

    suite.run("walking all entry numbers finds the one root", [](reck2::test::Suite& t) {
        const Example e;
        const Module& m = e.m;
        std::vector<BehaviorId> roots;
        for (std::uint32_t i = 0; i < m.entry_count(); ++i) {
            const BehaviorId b = m.as_behavior(m.entry(i));
            if (b && !m.behavior(b)->parent)
                roots.push_back(b);
        }
        RECK2_CHECK(t, (roots == std::vector<BehaviorId>{e.timer}));
        RECK2_CHECK(t, !m.entry(m.entry_count()));
    });

    suite.run("an operation owns its two inputs and its output", [](reck2::test::Suite& t) {
        const Example e;
        const Module& m = e.m;
        const Operation* op = m.operation(e.add);
        if (!RECK2_CHECK(t, op != nullptr))
            return;
        RECK2_CHECK(t, op->owner == e.timer);
        RECK2_CHECK(t, m.as_operation(m.param(op->out)->owner) == e.add);
        RECK2_CHECK(t, m.as_operation(m.param_in(op->in1)->owner) == e.add);
        RECK2_CHECK(t, m.param_in(op->in2)->name == "Pin 1");
        RECK2_CHECK(t, (m.param(op->out)->object_flags & object_flags::ParamOutParamOp) != 0);
        // The operation's parameters are in no behaviour's lists.
        RECK2_CHECK(t, m.behavior(e.timer)->input_params.size() == 1);
        RECK2_CHECK(t, m.behavior(e.timer)->output_params.empty());
    });

    suite.run("a stale or mistyped handle reads nothing", [](reck2::test::Suite& t) {
        const Example e;
        const Module& m = e.m;
        BehaviorId stale = e.test;
        ++stale.generation;
        RECK2_CHECK(t, m.behavior(stale) == nullptr);
        RECK2_CHECK(t, !m.kind(stale).has_value());
        RECK2_CHECK(t, m.kind(e.test) == Kind::Behavior);
        // Same number, other kind.
        RECK2_CHECK(t, m.io(IoId{e.test.index, e.test.generation}) == nullptr);
        RECK2_CHECK(t, !m.as_param(e.limit));
        RECK2_CHECK(t, m.behavior(BehaviorId{}) == nullptr);
    });

    suite.run("numbers are shared by all kinds; an import is one per GUID and version",
              [](reck2::test::Suite& t) {
                  Module m;
                  const PrototypeId p = m.add_prototype(OpGuid, 1);
                  RECK2_CHECK(t, m.add_prototype(OpGuid, 1) == p);
                  RECK2_CHECK(t, !(m.add_prototype(OpGuid, 2) == p));
                  const BehaviorId g = m.add_graph({}, "g");
                  const IoId in = m.add_input(g, "In");
                  RECK2_CHECK(t, p.index == 0 && g.index == 2 && in.index == 3);
                  RECK2_CHECK(t, m.entry_count() == 4);
              });

    suite.run("constructors refuse a missing graph or destination list, accept CK's nulls",
              [](reck2::test::Suite& t) {
                  Module m;
                  const BehaviorId block = m.add_block({}, m.add_prototype(OpGuid, 1), "b");
                  const IoId in = m.add_input(block, "In");
                  // A function block has no graph data (CKBehavior::AddSubBehavior,
                  // AddSubBehaviorLink return an error without m_GraphData).
                  RECK2_CHECK(t, !m.add_graph(block, "child"));
                  RECK2_CHECK(t, !m.add_link(block, in, in, 1));
                  // A local parameter has no destinations.
                  const ParamId local = m.add_local_param(block, Float, "l");
                  const ParamId out = m.add_output_param(block, Float, "o");
                  RECK2_CHECK(t, !m.add_destination(local, out));
                  RECK2_CHECK(t, m.add_destination(out, local));

                  // A link with null ends (CKBehaviorLink's constructor) is in the
                  // graph's list and in no IO's list.
                  const BehaviorId g = m.add_graph({}, "g");
                  const LinkId bare = m.add_link(g, {}, {}, 1);
                  RECK2_CHECK(t, bare && !m.link(bare)->start && !m.link(bare)->end);
                  RECK2_CHECK(t, (m.behavior(g)->links == std::vector<LinkId>{bare}));
                  RECK2_CHECK(t, m.io(in)->links.empty());
                  // A null source: SetDirectSource(NULL) unplugs and clears SHARED,
                  // ShareSourceWith(NULL) sets SHARED with no source.
                  const ParamInId pin = m.add_input_param(block, Float, "p");
                  const ParamInId other = m.add_input_param(block, Float, "q");
                  RECK2_CHECK(t, m.share_source(pin, other));
                  RECK2_CHECK(t, m.set_direct_source(pin, {}));
                  RECK2_CHECK(t, !m.param_in(pin)->source && !m.param_in(pin)->is_shared());
                  RECK2_CHECK(t, m.share_source(pin, {}));
                  RECK2_CHECK(t, !m.param_in(pin)->source && m.param_in(pin)->is_shared());
                  // A non-empty handle that is not valid is still refused.
                  ParamId stale = out;
                  ++stale.generation;
                  RECK2_CHECK(t, !m.set_direct_source(pin, stale));
              });

    suite.run("each IO keeps its own links in the order they were added", [](reck2::test::Suite& t) {
        Module m;
        const BehaviorId g = m.add_graph({}, "g");
        const IoId a = m.add_input(g, "A");
        const IoId b = m.add_input(g, "B");
        const IoId out = m.add_output(g, "Out");
        const LinkId a1 = m.add_link(g, a, out, 1);
        const LinkId b1 = m.add_link(g, b, out, 1);
        const LinkId a2 = m.add_link(g, a, out, 0);
        RECK2_CHECK(t, (m.behavior(g)->links == std::vector<LinkId>{a1, b1, a2}));
        RECK2_CHECK(t, (m.io(a)->links == std::vector<LinkId>{a1, a2}));
        RECK2_CHECK(t, (m.io(b)->links == std::vector<LinkId>{b1}));
    });

    suite.run("the state bits of each flag word", [](reck2::test::Suite& t) {
        using namespace behavior_flags;
        // ProgramMask is ~StateMask; the value is the one the spec states.
        RECK2_CHECK(t, StateMask == 0x90F00041u);
        RECK2_CHECK(t, (StateMask & LaunchedOnce) != 0);
        RECK2_CHECK(t, (ProgramMask & Locked) != 0);
        RECK2_CHECK(t, (StateMask & (Active | WaitsForMessage | ActivateNextFrame)) ==
                           (Active | WaitsForMessage | ActivateNextFrame));

        RECK2_CHECK(t, object_flags::state_mask(Kind::Io) == object_flags::IoActive);
        RECK2_CHECK(t, object_flags::state_mask(Kind::ParamIn) == object_flags::ParamDisabled);
        // CKMessage::AddParameter writes DELETEAFTERUSE on a CKParameter at run time.
        RECK2_CHECK(t, object_flags::state_mask(Kind::Param) ==
                           (object_flags::ParamDisabled | object_flags::ParamOutDeleteAfterUse));
        // On a link the same bit as IoOut is a run-time bit; on an IO it is the direction.
        RECK2_CHECK(t, (object_flags::program_mask(Kind::Io) & object_flags::IoOut) != 0);
        RECK2_CHECK(t, (object_flags::state_mask(Kind::Link) & object_flags::LinkActivatedLastFrame) != 0);
    });

    return suite.finish();
}
