#include "reck2/own/nodes.hpp"

#include <algorithm>
#include <vector>

#include "reck2/program/edit.hpp"
#include "test.hpp"

using namespace reck2::own;
using namespace reck2::program;

namespace {

struct Graph {
    Module m;
    BehaviorId g = m.add_graph({}, "G");
    BehaviorId a = m.add_graph(g, "A");
    IoId in = m.add_input(a, "In");
    IoId out = m.add_output(a, "Out");
    LinkId link = m.add_link(g, out, in, 2);
    ParamId local = m.add_local_param(g, {1, 2}, "L");
};

}  // namespace

int main() {
    reck2::test::Suite suite;

    suite.run("levelling gives each new entry a state, and a port and a link lie in the record that lists them",
              [](reck2::test::Suite& t) {
                  Graph p;
                  Nodes n;
                  RECK2_CHECK(t, n.level(p.m).size() == 6);
                  RECK2_CHECK(t, n.node(p.a)->shape == (NodeShape{1, 1, 0}));
                  RECK2_CHECK(t, n.port(p.in) == n.node(p.a)->inputs() && n.port(p.out) == n.node(p.a)->outputs());
                  RECK2_CHECK(t, n.countdown(p.link) == n.node(p.g)->countdowns() && !n.alone(p.in));
                  RECK2_CHECK(t, n.level(p.m).empty());
              });

    suite.run("an edit of a list moves the words and says whose place changed; a value stays where it is",
              [](reck2::test::Suite& t) {
                  Graph p;
                  Nodes n;
                  n.level(p.m);
                  n.value(p.local)->resize(4);
                  const std::uint8_t* const bytes = n.value(p.local)->data.get();
                  n.node(p.a)->flags = behavior_flags::Active;
                  *n.port(p.out) = PortActive;

                  const IoId more = p.m.add_input(p.a, "More");
                  n.add(p.m, more);
                  *n.port(more) = PortActive;
                  RECK2_CHECK(t, n.alone(more));
                  std::vector<Ref> moved;
                  n.level(p.m, p.a, moved);
                  const auto has = [&moved](Ref r) { return std::ranges::find(moved, r) != moved.end(); };
                  RECK2_CHECK(t, moved.size() == 4 && has(p.a) && has(p.in) && has(p.out) && has(more));
                  RECK2_CHECK(t, n.node(p.a)->flags == behavior_flags::Active && n.node(p.a)->shape.inputs == 2);
                  RECK2_CHECK(t, *n.port(p.in) == 0 && *n.port(more) == PortActive && *n.port(p.out) == PortActive);
                  RECK2_CHECK(t, n.port(more) == n.node(p.a)->inputs() + 1 && !n.alone(more));
                  RECK2_CHECK(t, n.value(p.local)->data.get() == bytes);
              });

    suite.run("a port and a link that leave their list keep their state in a place of their own",
              [](reck2::test::Suite& t) {
                  Graph p;
                  Nodes n;
                  n.level(p.m);
                  *n.port(p.in) = PortActive;
                  *n.countdown(p.link) = {7, 1};
                  remove_io(p.m, p.a, IoDirection::In, 0);
                  remove_sub_behavior_link(p.m, p.g, p.link);
                  n.level(p.m);
                  RECK2_CHECK(t, n.alone(p.in) && *n.port(p.in) == PortActive);
                  RECK2_CHECK(t, n.countdown(p.link)->left == 7 && n.countdown(p.link)->waiting == 1);
              });

    suite.run("the state of a freed entry goes with it, and a port outlives the record it lay in",
              [](reck2::test::Suite& t) {
                  Graph p;
                  Nodes n;
                  n.level(p.m);
                  *n.port(p.out) = PortActive;
                  remove_io(p.m, p.a, IoDirection::Out, 0);
                  p.m.free_entry(p.a);
                  n.level(p.m);
                  RECK2_CHECK(t, !n.node(p.a) && n.port(p.out) && *n.port(p.out) == PortActive);
              });

    suite.run("a copy has the same state in other places", [](reck2::test::Suite& t) {
        Graph p;
        Nodes n;
        n.level(p.m);
        *n.port(p.out) = PortActive;
        *n.countdown(p.link) = {5, 1};
        n.value(p.local)->resize(2);
        n.value(p.local)->data[1] = 9;
        const Nodes copy(n);
        RECK2_CHECK(t, copy.port(p.out) != n.port(p.out) && *copy.port(p.out) == PortActive);
        RECK2_CHECK(t, copy.port(p.out) == copy.node(p.a)->outputs() && copy.countdown(p.link)->left == 5);
        RECK2_CHECK(t, copy.value(p.local)->data != n.value(p.local)->data && copy.value(p.local)->data[1] == 9);
    });

    return suite.finish();
}
