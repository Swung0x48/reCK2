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
                  struct : Follower {
                      std::vector<Ref> all;
                      void moved(std::span<const Ref> entries) override { all.assign(entries.begin(), entries.end()); }
                  } follower;
                  n.follow(follower);
                  n.level(p.m, p.a);
                  const std::vector<Ref>& moved = follower.all;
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

    suite.run("packing puts records side by side and says who moved; a value stays; an edit takes one record out again",
              [](reck2::test::Suite& t) {
                  Graph p;
                  Nodes n;
                  n.level(p.m);
                  n.value(p.local)->resize(4);
                  const std::uint8_t* const bytes = n.value(p.local)->data.get();
                  *n.port(p.out) = PortActive;
                  *n.countdown(p.link) = {7, 1};
                  Node& g = *n.find(p.g);
                  Node& a = *n.find(p.a);
                  const std::uint32_t second = 16 + static_cast<std::uint32_t>(NodeRecord::bytes(g.record->shape));
                  struct : Follower {
                      std::size_t told = 0;
                      void moved(std::span<const Ref> entries) override { told += entries.size(); }
                  } follower;
                  n.follow(follower);
                  const Nodes::Placed placed[] = {{&g, 16}, {&a, second}};
                  const Block block = n.pack(placed, second + NodeRecord::bytes(a.record->shape));
                  RECK2_CHECK(t, follower.told == 5);  // two records, two ports, a link
                  RECK2_CHECK(t, reinterpret_cast<std::byte*>(a.record) == block.get() + second);
                  RECK2_CHECK(t, n.port(p.out) == a.record->outputs() && *n.port(p.out) == PortActive);
                  RECK2_CHECK(t, n.countdown(p.link) == g.record->countdowns() && n.countdown(p.link)->left == 7);

                  p.m.add_input(p.a, "More");
                  n.level(p.m);
                  RECK2_CHECK(t, g.memory == block && a.memory != block && *n.port(p.out) == PortActive);
                  RECK2_CHECK(t, n.value(p.local)->data.get() == bytes);
              });

    suite.run("a value of a fixed size lies in the arena and stays there; other values have allocations of their own",
              [](reck2::test::Suite& t) {
                  Module m;
                  Nodes n;
                  const auto made = [&](std::int32_t bytes, bool fixed) {
                      const ParamId p = m.new_param(ParamClass::Local, {1, 2}, std::nullopt);
                      n.add(m, p);
                      n.settle(p, fixed ? ValueKind::Fixed : ValueKind::Sized);
                      n.resize(p, bytes);
                      return p;
                  };
                  const auto at = [&n](ParamId p) { return n.value(p)->data.get(); };
                  const ParamId a = made(4, true);
                  const ParamId b = made(4, true);
                  const ParamId vector = made(12, true);
                  const ParamId text = made(4, false);
                  RECK2_CHECK(t, at(b) == at(a) + 4 && at(vector) == at(a) + 16 && !n.value(text)->arena);
                  RECK2_CHECK(t, n.value(a)->arena->values() == 3);
                  std::uint8_t* const place = at(b);
                  *place = 7;
                  for (int i = 0; i < 5000; ++i)
                      made(16, true);  // more than a chunk
                  RECK2_CHECK(t, at(b) == place && *place == 7);

                  m.free_entry(a);
                  std::uint8_t* const freed = at(a);
                  n.remove(a);
                  RECK2_CHECK(t, *freed == FreedByte);
                  const ParamId next = made(4, true);
                  RECK2_CHECK(t, at(next) == freed && *freed == 0);

                  ParamId of_file;
                  {
                      const Nodes::FileValues scope(n);
                      of_file = made(4, true);
                  }
                  RECK2_CHECK(t, n.value(of_file)->arena != n.value(b)->arena && n.value(of_file)->arena->values() == 1);
                  RECK2_CHECK(t, n.value(made(4, true))->arena == n.value(b)->arena);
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
