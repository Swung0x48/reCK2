#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "reck2/program/classes.hpp"
#include "reck2/program/edit.hpp"
#include "reck2/program/flags.hpp"
#include "reck2/program/program.hpp"
#include "reck2/program/sort.hpp"
#include "test.hpp"

using namespace reck2::program;

namespace {

constexpr Guid Float{0x47884c3f, 0x432c2c20};
constexpr Guid OpGuid{0x1a2b3c4d, 0x00000001};
constexpr Guid TestGuid{0x1a2b3c4d, 0x00000002};
constexpr Guid AddGuid{0x5e6f7081, 0x00000003};
constexpr Guid Entity3dType{0x5b8a05d5, 0x31ea28d4};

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

        m.set_source_raw(op_pin0, verify_time);
        m.set_source_raw(op_pin1, m.operation(add)->out);
        m.add_destination_raw(op_pout, verify_time);
        m.set_source_raw(test_pin0, op_pout);
        m.share_source_raw(test_pin1, limit);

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
                  RECK2_CHECK(t, !m.add_destination_raw(local, out));
                  RECK2_CHECK(t, m.add_destination_raw(out, local));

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
                  RECK2_CHECK(t, m.share_source_raw(pin, other));
                  RECK2_CHECK(t, m.set_source_raw(pin, {}));
                  RECK2_CHECK(t, !m.param_in(pin)->source && !m.param_in(pin)->is_shared());
                  RECK2_CHECK(t, m.share_source_raw(pin, {}));
                  RECK2_CHECK(t, !m.param_in(pin)->source && m.param_in(pin)->is_shared());
                  // A non-empty handle that is not valid is still refused.
                  ParamId stale = out;
                  ++stale.generation;
                  RECK2_CHECK(t, !m.set_source_raw(pin, stale));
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
        RECK2_CHECK(t, StateMask == 0x90F00841u);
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


    // ------------------------------------------------------------ S3: edits

    suite.run("the two sorts keep CK's order of equal priorities", [](reck2::test::Suite& t) {
        // XDeterministicQSort below the cutoff is a selection sort that swaps
        // the maximum to the end: two equal keys trade places.
        std::vector<int> two{1, 2};
        quick_sort(two, [](int, int) { return 0; });
        RECK2_CHECK(t, (two == std::vector<int>{2, 1}));
        // Above the cutoff: the permutation XDeterministicQSort gives for these
        // priorities (taken from the reference header).
        const int prios[12] = {0, 2, 0, 1, 2, 0, 1, 0, 2, 1, 0, 0};
        std::vector<int> tags{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
        quick_sort(tags, [&prios](int a, int b) { return prios[b] - prios[a]; });
        RECK2_CHECK(t, (tags == std::vector<int>{1, 8, 4, 3, 6, 9, 7, 2, 5, 0, 10, 11}));
        // BubbleSort is stable.
        std::vector<std::pair<int, int>> v{{0, 0}, {5, 1}, {0, 2}, {5, 3}};
        bubble_sort(v, [](auto a, auto b) { return b.first - a.first; });
        RECK2_CHECK(t, (v == std::vector<std::pair<int, int>>{{5, 1}, {5, 3}, {0, 0}, {0, 2}}));
        // ck_qsort is the sort RECK2_SORT names.
        std::vector<int> pair{1, 2};
        ck_qsort(pair, [](int, int) { return 0; });
        const bool original = sort_option_name() == "original";
        RECK2_CHECK(t, pair == (original ? std::vector<int>{2, 1} : std::vector<int>{1, 2}));
    });

    suite.run("the class table follows the CK2 headers", [](reck2::test::Suite& t) {
        const ClassHierarchy c;
        RECK2_CHECK(t, c.is_child_of(class_id::Object3d, class_id::RenderObject));
        RECK2_CHECK(t, c.is_child_of(class_id::Place, class_id::Entity3d));
        RECK2_CHECK(t, c.is_child_of(class_id::ParameterLocal, class_id::Parameter));
        RECK2_CHECK(t, !c.is_child_of(class_id::BeObject, class_id::Entity3d));
        RECK2_CHECK(t, c.is_child_of(200, 200) && !c.is_child_of(200, class_id::Object));
        ClassHierarchy plugin;
        RECK2_CHECK(t, plugin.add(200, class_id::Object3d) && plugin.is_child_of(200, class_id::BeObject));
    });

    suite.run("AddSubBehavior: re-sort, TOPMOST, parent, owner, class; old parent keeps it", [](reck2::test::Suite& t) {
        Module m;
        m.declare_object(7, {class_id::Object3d, Entity3dType});
        const BehaviorId g = m.add_graph({}, "g");
        RECK2_CHECK(t, set_owner(m, g, 7) && m.behavior(g)->owner_object == 7);
        const BehaviorId a = m.new_behavior("a");
        const BehaviorId b = m.new_behavior("b");
        const BehaviorId c = m.new_behavior("c");
        set_priority(m, c, 5);
        set_compatible_class_id(m, b, class_id::Entity3d);
        RECK2_CHECK(t, add_sub_behavior(m, g, a));
        RECK2_CHECK(t, add_sub_behavior(m, g, b));
        // Equal priorities: under the original sort the selection sort swaps a
        // and b; the stable sort keeps them (next case).
        if constexpr (sort_option_name() == "original")
            RECK2_CHECK(t, (m.behavior(g)->children == std::vector<BehaviorId>{b, a}));
        RECK2_CHECK(t, add_sub_behavior(m, g, c));
        RECK2_CHECK(t, m.behavior(g)->children.front() == c);
        RECK2_CHECK(t, (m.behavior(a)->flags & behavior_flags::Topmost) == 0);
        RECK2_CHECK(t, m.behavior(a)->parent == g && m.behavior(a)->owner_object == 7);
        RECK2_CHECK(t, m.behavior(g)->compatible_class == class_id::Entity3d);
        // The owner (a 3D object) does not fit a block for 2D entities.
        const BehaviorId sprite = m.new_behavior("s");
        set_compatible_class_id(m, sprite, class_id::Entity2d);
        RECK2_CHECK(t, !add_sub_behavior(m, g, sprite));
        RECK2_CHECK(t, !add_sub_behavior(m, g, g));
        // Moving a into another graph leaves it in g's list too.
        const BehaviorId h = m.add_graph({}, "h");
        RECK2_CHECK(t, add_sub_behavior(m, h, a));
        RECK2_CHECK(t, m.behavior(a)->parent == h);
        RECK2_CHECK(t, std::count(m.behavior(g)->children.begin(), m.behavior(g)->children.end(), a) == 1);
        // Listing alone does not ask for the class: whoever set parent and owner has.
        list_sub_behavior(m, g, sprite);
        RECK2_CHECK(t, std::count(m.behavior(g)->children.begin(), m.behavior(g)->children.end(), sprite) == 1);
    });

    suite.run("RECK2_SORT=stable: equal priorities keep their order on every sort", [](reck2::test::Suite& t) {
        if constexpr (sort_option_name() == "stable") {
            Module m;
            const BehaviorId g = m.add_graph({}, "g");
            const BehaviorId a = m.new_behavior("a");
            const BehaviorId b = m.new_behavior("b");
            const BehaviorId c = m.new_behavior("c");
            add_sub_behavior(m, g, a);
            add_sub_behavior(m, g, b);
            RECK2_CHECK(t, (m.behavior(g)->children == std::vector<BehaviorId>{a, b}));
            // Two more sorts of g: c goes in, then its priority moves it first.
            add_sub_behavior(m, g, c);
            set_priority(m, c, 5);
            RECK2_CHECK(t, (m.behavior(g)->children == std::vector<BehaviorId>{c, a, b}));
        } else {
            (void)t;
        }
    });

    suite.run("RemoveSubBehavior: TOPMOST back, parent cleared, class recomputed", [](reck2::test::Suite& t) {
        Module m;
        const BehaviorId g = m.add_graph({}, "g");
        const BehaviorId a = m.new_behavior("a");
        const BehaviorId b = m.new_behavior("b");
        set_compatible_class_id(m, a, class_id::Entity3d);
        set_compatible_class_id(m, b, class_id::Object3d);
        add_sub_behavior(m, g, a);
        add_sub_behavior(m, g, b);
        RECK2_CHECK(t, m.behavior(g)->compatible_class == class_id::Object3d);
        RECK2_CHECK(t, remove_sub_behavior(m, g, b) == b);
        RECK2_CHECK(t, (m.behavior(b)->flags & behavior_flags::Topmost) != 0 && !m.behavior(b)->parent);
        RECK2_CHECK(t, m.behavior(g)->compatible_class == class_id::Entity3d);
        RECK2_CHECK(t, remove_sub_behavior(m, g, std::size_t{0}) == a);
        RECK2_CHECK(t, m.behavior(g)->compatible_class == class_id::BeObject);
        RECK2_CHECK(t, !remove_sub_behavior(m, g, std::size_t{0}));
    });

    suite.run("SetPriority re-sorts the parent, or the owner's scripts (stable)", [](reck2::test::Suite& t) {
        Module m;
        m.declare_object(3, {class_id::BeObject, ParamTypeBeObject});
        const BehaviorId s1 = m.add_graph({}, "s1");
        const BehaviorId s2 = m.add_graph({}, "s2");
        const BehaviorId s3 = m.add_graph({}, "s3");
        for (const BehaviorId s : {s1, s2, s3}) {
            set_type(m, s, BehaviorType::Script);
            RECK2_CHECK(t, attach_script(m, 3, s));
        }
        RECK2_CHECK(t, (*m.scripts(3) == std::vector<BehaviorId>{s1, s2, s3}));
        set_priority(m, s3, 1);
        RECK2_CHECK(t, (*m.scripts(3) == std::vector<BehaviorId>{s3, s1, s2}));

        const BehaviorId g = m.add_graph({}, "g");
        const BehaviorId a = m.new_behavior("a");
        const BehaviorId b = m.new_behavior("b");
        add_sub_behavior(m, g, a);
        add_sub_behavior(m, g, b);  // {b, a}
        set_priority(m, a, 2);
        RECK2_CHECK(t, (m.behavior(g)->children == std::vector<BehaviorId>{a, b}));
    });

    suite.run("AddScript / RemoveScript: refusals, owner down the tree, myself locals", [](reck2::test::Suite& t) {
        Module m;
        m.declare_object(3, {class_id::Object3d, Entity3dType});
        m.declare_object(4, {class_id::Group, ParamTypeBeObject});
        const BehaviorId s = m.add_graph({}, "s");
        set_compatible_class_id(m, s, class_id::Entity3d);
        const BehaviorId child = m.add_graph(s, "child");
        const ParamId me = m.add_local_param(child, Float, "me");
        RECK2_CHECK(t, set_as_myself_parameter(m, me, true));
        RECK2_CHECK(t, m.param(me)->type == ParamTypeBeObject);  // no owner yet

        RECK2_CHECK(t, !attach_script(m, 4, s));  // a group is no 3D entity
        RECK2_CHECK(t, !attach_script(m, 5, s));  // not a declared object
        RECK2_CHECK(t, attach_script(m, 3, s));
        RECK2_CHECK(t, !attach_script(m, 3, s));  // already there
        RECK2_CHECK(t, m.behavior(child)->owner_object == 3);
        RECK2_CHECK(t, m.param(me)->type == Entity3dType);

        RECK2_CHECK(t, detach_script(m, 3, s) == s);
        RECK2_CHECK(t, m.scripts(3) == nullptr);
        RECK2_CHECK(t, m.behavior(child)->owner_object == 0 && m.param(me)->type == ParamTypeBeObject);
    });

    suite.run("InitFromPrototype builds the block; binding, kernels, LOCKED up the parents", [](reck2::test::Suite& t) {
        Module m;
        const BehaviorId g = m.add_graph({}, "g");
        const BehaviorId block = m.new_behavior("");
        add_sub_behavior(m, g, block);
        PrototypeDesc d;
        d.name = "Timer";
        d.behavior_flags = behavior_flags::Locked | behavior_flags::Targetable;
        d.apply_to = class_id::Entity3d;
        d.has_function = true;
        d.inputs = {{"In", object_flags::IoIn}, {"Loop In", object_flags::IoIn}};
        d.outputs = {{"Out", object_flags::IoOut}};
        d.input_params = {{"Time", Float}};
        d.output_params = {{"Elapsed", Float}};
        d.local_params = {{"t", Float}, {std::nullopt, Float}};  // DeclareLocalParameter(NULL, ...)
        const PrototypeId timer = m.add_prototype(TestGuid, 0x10000);
        RECK2_CHECK(t, init_from_prototype(m, block, timer, d));
        const Behavior& b = *m.behavior(block);
        RECK2_CHECK(t, b.name == "Timer" && b.prototype == timer && b.binding == timer);
        RECK2_CHECK(t, b.function == (Kernel{timer, 0}) && b.callback == Kernel{});
        RECK2_CHECK(t, b.compatible_class == class_id::Entity3d);
        RECK2_CHECK(t, (b.flags & (behavior_flags::Targetable | behavior_flags::BuildingBlock)) ==
                           (behavior_flags::Targetable | behavior_flags::BuildingBlock));
        RECK2_CHECK(t, (m.behavior(g)->flags & behavior_flags::Locked) != 0);
        RECK2_CHECK(t, b.inputs.size() == 2 && m.io(b.inputs[1])->name == "Loop In" && m.io(b.inputs[1])->is_input());
        RECK2_CHECK(t, m.io(b.outputs[0])->owner == block && m.io(b.outputs[0])->is_output());
        RECK2_CHECK(t, m.param_in(b.input_params[0])->name == "Time");
        // CK names them with SetName(name, TRUE): NAMESHARED.
        RECK2_CHECK(t, (b.object_flags & object_flags::NameShared) != 0);
        RECK2_CHECK(t, (m.io(b.inputs[0])->object_flags & object_flags::NameShared) != 0);
        RECK2_CHECK(t, m.param(b.output_params[0])->name == "Elapsed" && m.param(b.local_params[0])->name == "t");
        // SetName(NULL, TRUE) keeps the name NULL and NAMESHARED clear.
        RECK2_CHECK(t, !m.param(b.local_params[1])->name &&
                           (m.param(b.local_params[1])->object_flags & object_flags::NameShared) == 0);
        // A graph has no block data: nothing to init or bind.
        RECK2_CHECK(t, !init_from_prototype(m, g, timer, d));
    });

    suite.run("SetPrototypeGuid and SetFunction do not rebind", [](reck2::test::Suite& t) {
        Module m;
        const PrototypeId p = m.add_prototype(OpGuid, 1);
        const BehaviorId block = m.add_block({}, p, "b");
        PrototypeDesc d;
        d.has_function = true;
        d.has_callback = true;
        init_fct_ptr_from_prototype(m, block, p, d);
        RECK2_CHECK(t, set_prototype_guid(m, block, TestGuid));
        const Behavior& b = *m.behavior(block);
        RECK2_CHECK(t, m.prototype(b.prototype)->guid == TestGuid && m.prototype(b.prototype)->version == 1);
        RECK2_CHECK(t, b.binding == p && b.function == (Kernel{p, 0}) && b.callback == (Kernel{p, 0}));
        RECK2_CHECK(t, set_function(m, block, Kernel{{}, 42}));
        RECK2_CHECK(t, m.behavior(block)->function == (Kernel{{}, 42}) && m.behavior(block)->callback == (Kernel{p, 0}));
        // InitFctPtrFromGuid sets the GUID first, then binds.
        const PrototypeId q = m.add_prototype(AddGuid, 3);
        PrototypeDesc none;
        RECK2_CHECK(t, init_fct_ptr_from_guid(m, block, q, none));
        RECK2_CHECK(t, m.prototype(m.behavior(block)->prototype)->guid == AddGuid);
        RECK2_CHECK(t, m.behavior(block)->binding == q && m.behavior(block)->callback == Kernel{});
        RECK2_CHECK(t, m.behavior(block)->function == (Kernel{{}, 42}));  // the proto gave no function
    });

    suite.run("UseGraph / UseFunction swap the data; dropped children keep their parent", [](reck2::test::Suite& t) {
        Module m;
        const BehaviorId g = m.add_graph({}, "g");
        const BehaviorId child = m.add_graph(g, "c");
        RECK2_CHECK(t, use_function(m, g));
        RECK2_CHECK(t, m.behavior(g)->kind == BehaviorKind::Function && m.behavior(g)->children.empty());
        RECK2_CHECK(t, m.behavior(child)->parent == g);
        RECK2_CHECK(t, (m.behavior(g)->flags & behavior_flags::UseFunction) != 0);
        set_prototype_guid(m, g, OpGuid);
        RECK2_CHECK(t, use_graph(m, g));
        RECK2_CHECK(t, !m.behavior(g)->prototype && (m.behavior(g)->flags & behavior_flags::BuildingBlock) == 0);
    });

    suite.run("UseTarget creates and destroys Target; the parent's class follows", [](reck2::test::Suite& t) {
        Module m;
        const BehaviorId g = m.add_graph({}, "g");
        const BehaviorId b = m.new_behavior("b");
        set_compatible_class_id(m, b, class_id::Entity3d);
        add_sub_behavior(m, g, b);
        RECK2_CHECK(t, m.behavior(g)->compatible_class == class_id::Entity3d);
        RECK2_CHECK(t, !use_target(m, b, true, Entity3dType));  // not targetable
        set_as_targetable(m, b, true);
        RECK2_CHECK(t, use_target(m, b, true, Entity3dType));
        const ParamInId target = m.behavior(b)->target;
        RECK2_CHECK(t, m.param_in(target)->name == "Target" && m.param_in(target)->owner == Ref(b));
        RECK2_CHECK(t, m.behavior(g)->compatible_class == class_id::BeObject);
        RECK2_CHECK(t, set_as_targetable(m, b, false));
        RECK2_CHECK(t, !m.behavior(b)->target && m.param_in(target) == nullptr);
        RECK2_CHECK(t, m.behavior(g)->compatible_class == class_id::Entity3d);
    });

    suite.run("IO edits: create, remove, replace with NULL, delete, set type", [](reck2::test::Suite& t) {
        Module m;
        const BehaviorId g = m.add_graph({}, "g");
        const BehaviorId b = m.add_graph(g, "b");
        m.behavior_mut(b)->object_flags |= object_flags::Dynamic;
        const IoId in = create_io(m, b, IoDirection::In, "In");
        const IoId out = create_io(m, b, IoDirection::Out, "Out");
        RECK2_CHECK(t, (m.io(in)->object_flags & object_flags::Dynamic) == object_flags::Dynamic);
        const LinkId l = m.add_link(g, out, in, 1);

        RECK2_CHECK(t, remove_io(m, b, IoDirection::In, 0) == in && m.io(in)->owner == b);
        RECK2_CHECK(t, replace_io(m, b, IoDirection::Out, 0, {}) == out);
        RECK2_CHECK(t, !remove_io(m, b, IoDirection::Out, 0));  // a NULL slot cannot be removed
        RECK2_CHECK(t, replace_io(m, b, IoDirection::Out, 0, out) == IoId{});
        RECK2_CHECK(t, set_io_type(m, in, object_flags::IoOut) && m.io(in)->is_output());

        // DeleteOutput: the link in the parent graph loses its start.
        RECK2_CHECK(t, delete_io(m, b, IoDirection::Out, 0));
        RECK2_CHECK(t, m.io(out) == nullptr && m.behavior(b)->outputs.empty());
        RECK2_CHECK(t, !m.link(l)->start && m.link(l)->end == in);
    });

    suite.run("link edits: ends move between IO lists, removal leaves the IO list", [](reck2::test::Suite& t) {
        Module m;
        const BehaviorId g = m.add_graph({}, "g");
        const IoId a = m.add_input(g, "A");
        const IoId b = m.add_input(g, "B");
        const IoId out = m.add_output(g, "Out");
        const LinkId l1 = m.add_link(g, a, out, 1);
        const LinkId l2 = m.add_link(g, b, out, 1);
        RECK2_CHECK(t, set_link_start(m, l1, b));
        RECK2_CHECK(t, m.io(a)->links.empty());
        RECK2_CHECK(t, (m.io(b)->links == std::vector<LinkId>{l2, l1}));
        RECK2_CHECK(t, !set_link_start(m, l1, {}) && !set_link_end(m, l1, {}));

        const LinkId bare = m.new_link();
        RECK2_CHECK(t, set_link_start(m, bare, a) && set_link_end(m, bare, out));
        RECK2_CHECK(t, add_sub_behavior_link(m, g, bare) && add_sub_behavior_link(m, g, bare));
        RECK2_CHECK(t, m.behavior(g)->links.size() == 3);  // AddIfNotHere
        RECK2_CHECK(t, remove_sub_behavior_link(m, g, bare) == bare);
        RECK2_CHECK(t, (m.io(a)->links == std::vector<LinkId>{bare}));  // still in the start IO's list
        RECK2_CHECK(t, set_link_delay(m, l1, 40000) && m.link(l1)->initial_delay == -25536);
    });

    suite.run("parameter lists: insert, export, replace, remove", [](reck2::test::Suite& t) {
        Module m;
        const BehaviorId b = m.add_graph({}, "b");
        const BehaviorId other = m.add_graph({}, "o");
        const ParamInId p0 = create_input_param(m, b, Float, "p0");
        const ParamInId p1 = insert_input_param(m, b, 0, Float, "p1");
        RECK2_CHECK(t, (m.behavior(b)->input_params == std::vector<ParamInId>{p1, p0}));
        const ParamInId lost = insert_input_param(m, b, 5, Float, "lost");
        RECK2_CHECK(t, m.behavior(b)->input_params.size() == 2 && m.param_in(lost)->owner == Ref(b));
        const ParamInId foreign = m.add_input_param(other, Float, "f");
        RECK2_CHECK(t, export_input_param(m, b, foreign) && m.param_in(foreign)->owner == Ref(other));
        RECK2_CHECK(t, !replace_input_param(m, b, 0, {}));
        RECK2_CHECK(t, replace_input_param(m, b, 0, lost) == p1);
        RECK2_CHECK(t, remove_input_param(m, b, 0) == lost);
        RECK2_CHECK(t, (m.behavior(b)->input_params == std::vector<ParamInId>{p0, foreign}));
        const ParamId local = m.new_param(ParamClass::Local, Float, "l");
        RECK2_CHECK(t, !add_output_param(m, b, local) && add_local_param(m, b, local));
    });

    suite.run("SetType with UpdateSource reaches the parent's local through shared inputs", [](reck2::test::Suite& t) {
        Module m;
        const BehaviorId g = m.add_graph({}, "g");
        const ParamId local = m.add_local_param(g, Float, "l");
        const BehaviorId sub = m.add_graph(g, "sub");
        const ParamInId exported = m.add_input_param(g, Float, "e");
        const ParamInId pin = m.add_input_param(sub, Float, "p");
        set_direct_source(m, exported, local);  // e is g's, l is g's: not the parent of g
        share_source_with(m, pin, exported);
        RECK2_CHECK(t, set_param_in_type(m, pin, Entity3dType, true, "obj"));
        RECK2_CHECK(t, m.param_in(pin)->type == Entity3dType && m.param_in(exported)->type == Entity3dType);
        RECK2_CHECK(t, m.param_in(exported)->name == "obj");
        // The local belongs to g, which is not the parent of g: it keeps its type.
        RECK2_CHECK(t, m.param(local)->type == Float);
        const ParamInId direct = m.add_input_param(sub, Float, "d");
        set_direct_source(m, direct, local);
        RECK2_CHECK(t, set_param_in_type(m, direct, Entity3dType, true, std::nullopt));
        RECK2_CHECK(t, m.param(local)->type == Entity3dType && m.param(local)->name == "l");
    });

    suite.run("the edit layer makes CK's source and destination refusals", [](reck2::test::Suite& t) {
        Module m;
        const BehaviorId b = m.add_graph({}, "b");
        const ParamInId x = m.add_input_param(b, Float, "x");
        const ParamInId y = m.add_input_param(b, Float, "y");
        RECK2_CHECK(t, share_source_with(m, x, y));
        RECK2_CHECK(t, !share_source_with(m, y, x));  // y -> x -> y
        RECK2_CHECK(t, !share_source_with(m, x, x));

        const ParamId o1 = m.add_output_param(b, Float, "o1");
        const ParamId o2 = m.add_output_param(b, Float, "o2");
        const ParamId me = m.add_local_param(b, Float, "me");
        set_as_myself_parameter(m, me, true);
        RECK2_CHECK(t, add_destination(m, o1, o2));
        RECK2_CHECK(t, !add_destination(m, o1, o2));  // already there
        RECK2_CHECK(t, !add_destination(m, o2, o1));  // o2 -> o1 -> o2
        RECK2_CHECK(t, !add_destination(m, o1, o1));
        RECK2_CHECK(t, !add_destination(m, o1, me));  // a "myself" local
        RECK2_CHECK(t, !add_destination(m, o1, {}));
        RECK2_CHECK(t, remove_destination(m, o1, o2) && m.param(o1)->destinations.empty());
    });

    suite.run("operations: Reconstruct makes missing parameters, Update names them", [](reck2::test::Suite& t) {
        Module m;
        const BehaviorId g = m.add_graph({}, "g");
        const OperationId op = m.new_operation("");
        RECK2_CHECK(t, reconstruct_operation(m, op, AddGuid, Float, Float, Entity3dType, "Addition"));
        const Operation& o = *m.operation(op);
        RECK2_CHECK(t, o.name == "Addition" && o.operation == AddGuid);
        RECK2_CHECK(t, m.param_in(o.in1)->name == "Pin 0" && m.param_in(o.in2)->type == Entity3dType);
        RECK2_CHECK(t, m.param(o.out)->owner == Ref(op) &&
                           (m.param(o.out)->object_flags & object_flags::ParamOutParamOp) != 0);
        RECK2_CHECK(t, add_parameter_operation(m, g, op) && m.operation(op)->owner == g);
        RECK2_CHECK(t, add_parameter_operation(m, g, op) && m.behavior(g)->operations.size() == 1);
        RECK2_CHECK(t, remove_parameter_operation(m, g, op) == op && !m.operation(op)->owner);
    });

    suite.run("structure versions: once per edit or batch, both roots on a move, none on refusal",
              [](reck2::test::Suite& t) {
                  Module m;
                  const BehaviorId g = m.add_graph({}, "g");
                  const BehaviorId c = m.add_graph(g, "c");
                  const auto v = [&m](BehaviorId b) { return m.behavior(b)->structure_version; };
                  set_priority(m, c, 3);
                  RECK2_CHECK(t, v(g) == 1);
                  {
                      Batch batch(m);
                      create_io(m, c, IoDirection::In, "In");
                      create_io(m, g, IoDirection::Out, "Out");
                      RECK2_CHECK(t, v(g) == 1);
                  }
                  RECK2_CHECK(t, v(g) == 2);
                  const std::uint32_t before = v(c);
                  remove_sub_behavior(m, g, c);
                  RECK2_CHECK(t, v(g) == 3 && v(c) == before + 1);
                  RECK2_CHECK(t, !add_sub_behavior(m, g, g) && v(g) == 3);
                  // A state bit alone is not an edit.
                  set_flags(m, g, m.behavior(g)->flags | behavior_flags::Active);
                  RECK2_CHECK(t, v(g) == 3);
              });

    suite.run("whole-word flag writes keep only program bits", [](reck2::test::Suite& t) {
        Module m;
        const BehaviorId g = m.add_graph({}, "g");
        const IoId a = m.add_input(g, "A");
        const LinkId l = m.add_link(g, a, a, 1);
        const auto v = [&m, g] { return m.behavior(g)->structure_version; };
        // CKBehaviorLink::SetFlags: ACTIVATEDLASTFRAME is state, RESERVED program.
        RECK2_CHECK(t, set_link_flags(m, l, object_flags::LinkActivatedLastFrame) && v() == 0);
        RECK2_CHECK(t, set_link_flags(m, l, object_flags::LinkReserved) && v() == 1);
        RECK2_CHECK(t, (m.link(l)->object_flags & object_flags::LinkReserved) != 0);
        // CKBehaviorIO::SetOldFlags: 0x02 is OUT, 0x100 (active) is state.
        RECK2_CHECK(t, set_io_old_flags(m, a, 0x102) && m.io(a)->is_output() && !m.io(a)->is_input());
        RECK2_CHECK(t, (m.io(a)->object_flags & object_flags::IoActive) == 0 && v() == 2);
        RECK2_CHECK(t, modify_flags(m, g, behavior_flags::Script, 0) && v() == 3);
    });

    suite.run("destroy: the closure, unhooking, notification, number reuse", [](reck2::test::Suite& t) {
        Example e;
        Module& m = e.m;
        const std::vector<Ref> closure = dependencies(m, std::vector<Ref>{e.test});
        RECK2_CHECK(t, closure.front() == Ref(e.test) && closure.size() == 6);  // test, in, 2 outs, 2 pins

        // Without notification the parameter that read from the going output
        // keeps a stale source; with it, sources and destinations are dropped.
        const ParamInId reader = m.add_input_param(e.timer, Float, "reader");
        set_direct_source(m, reader, e.op_pout);
        destroy(m, dependencies(m, std::vector<Ref>{e.op}), true);
        RECK2_CHECK(t, m.behavior(e.op) == nullptr && m.io(e.op_in) == nullptr);
        RECK2_CHECK(t, (m.behavior(e.timer)->children == std::vector<BehaviorId>{e.test}));
        RECK2_CHECK(t, !m.param_in(reader)->source && !m.param_in(e.test_pin0)->source);
        // The IOs went with their owner, so CKBehaviorIO::PreDelete left the
        // graph's links alone: their ends now dangle (stale handles).
        RECK2_CHECK(t, m.link(e.loop)->end == e.op_in && m.io(m.link(e.loop)->end) == nullptr);

        // Without notification a reader of a going output keeps a stale source.
        const ParamInId late = m.add_input_param(e.timer, Float, "late");
        const ParamId kept = m.add_output_param(e.test, Float, "kept");
        set_direct_source(m, late, kept);
        destroy(m, dependencies(m, std::vector<Ref>{e.test}), false);
        RECK2_CHECK(t, m.param_in(late)->source == Ref(kept) && m.param(kept) == nullptr);
        RECK2_CHECK(t, m.behavior(e.timer)->children.empty());
        // A freed number comes back with a new generation.
        const IoId fresh = m.new_io("fresh");
        RECK2_CHECK(t, fresh.generation > 1 && m.io(fresh) != nullptr);
    });

    suite.run("stale slots are removed; owner side effects of target and local owners", [](reck2::test::Suite& t) {
        Module m;
        m.declare_object(3, {class_id::Object3d, Entity3dType});
        // CKParameterOut::PreDelete leaves the output in a list whose root is
        // not a script; the dangling slot is not NULL, so it can be removed.
        const BehaviorId g = m.add_graph({}, "g");
        const ParamId out = m.add_output_param(g, Float, "o");
        const Ref going[] = {out};
        destroy(m, going, true);
        RECK2_CHECK(t, m.behavior(g)->output_params.size() == 1 && m.param(out) == nullptr);
        RECK2_CHECK(t, remove_output_param(m, g, 0) == out && m.behavior(g)->output_params.empty());

        // ReplaceTargetParameter gives the new target to the behaviour.
        const BehaviorId b = m.add_graph({}, "b");
        modify_flags(m, b, behavior_flags::Targetable, 0);
        use_target(m, b, true, Entity3dType);
        const ParamInId first = m.behavior(b)->target;
        const ParamInId other = m.add_input_param(g, Entity3dType, "other");
        RECK2_CHECK(t, replace_target_parameter(m, b, other) == first);
        RECK2_CHECK(t, m.behavior(b)->target == other && m.param_in(other)->owner == Ref(b));

        // A "myself" local takes the type of its new owner's object.
        const ParamId me = m.add_local_param(g, Float, "me");
        set_as_myself_parameter(m, me, true);
        set_owner(m, b, 3);
        RECK2_CHECK(t, set_param_owner(m, me, b) && m.param(me)->type == Entity3dType);
    });

    suite.run("copy: references inside the set are remapped, links join IO lists in item order",
              [](reck2::test::Suite& t) {
                  Module m;
                  const BehaviorId g = m.add_graph({}, "g");
                  const IoId gin = m.add_input(g, "In");
                  const BehaviorId b = m.add_graph(g, "b");
                  const IoId bin = m.add_input(b, "In");
                  const ParamId out = m.add_output_param(b, Float, "o");
                  const ParamId dest = m.add_local_param(g, Float, "d");
                  m.add_destination_raw(out, dest);
                  const LinkId inner = m.add_link(b, bin, bin, 1);

                  // Copy b with its IO, link and output; g and its IO stay.
                  const LinkId outer = m.add_link(g, gin, bin, 1);
                  std::vector<CopyItem> items;
                  std::uint32_t id = 100;
                  for (const Ref r : dependencies(m, std::vector<Ref>{b}))
                      items.push_back({r, id++});
                  items.push_back({outer, id++});
                  const std::vector<Ref> copies = copy(m, items, {});
                  const BehaviorId b2 = m.as_behavior(copies[0]);
                  const Behavior& nb = *m.behavior(b2);
                  RECK2_CHECK(t, nb.object_id == 100 && nb.parent == g && nb.name == "b");
                  RECK2_CHECK(t, nb.inputs.size() == 1 && nb.inputs[0] != bin && m.io(nb.inputs[0])->owner == b2);
                  RECK2_CHECK(t, nb.links.size() == 1 && nb.links[0] != inner);
                  RECK2_CHECK(t, m.link(nb.links[0])->start == nb.inputs[0]);
                  RECK2_CHECK(t, (m.io(nb.inputs[0])->links == std::vector<LinkId>{nb.links[0]}));
                  RECK2_CHECK(t, (m.param(nb.output_params[0])->destinations == std::vector<ParamId>{dest}));
                  // The copy is not in g's children; the copied outer link starts at g's
                  // own IO, whose list gets it appended.
                  RECK2_CHECK(t, m.behavior(g)->children.size() == 1);
                  const LinkId outer2 = m.as_link(copies.back());
                  RECK2_CHECK(t, (m.io(gin)->links == std::vector<LinkId>{outer, outer2}));
                  RECK2_CHECK(t, m.link(outer2)->end == nb.inputs[0]);
              });

    return suite.finish();
}
