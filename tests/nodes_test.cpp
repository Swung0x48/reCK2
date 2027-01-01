#include "reck2/own/nodes.hpp"

#include <algorithm>
#include <stdexcept>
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

    suite.run("leveling gives each new entry a state, and a port and a link lie in the record that lists them",
              [](reck2::test::Suite& t) {
                  Graph p;
                  Nodes n;
                  RECK2_CHECK(t, n.level(p.m).size() == 6);
                  RECK2_CHECK(t, n.node(p.a)->shape == (NodeShape{1, 1, 0, 1}) && n.node(p.g)->shape == (NodeShape{0, 0, 1, 1}));
                  RECK2_CHECK(t, n.port(p.in) == n.find(p.a)->port(0) && n.port(p.out) == n.find(p.a)->output(0));
                  RECK2_CHECK(t, n.countdown(p.link) == n.find(p.g)->countdown(0) && !n.alone(p.in));
                  RECK2_CHECK(t, n.level(p.m).empty());
              });

    suite.run("whether a child is on or waits is a bit in the record of the graph that lists it, by its number, and goes "
              "with it through edits, a pack and a copy; of a node no list has, in its own flags",
              [](reck2::test::Suite& t) {
                  Graph p;
                  const BehaviorId b = p.m.add_graph(p.g, "B");
                  Nodes n;
                  n.level(p.m);
                  const auto masks = [&p](const Nodes& of) { return *of.find(p.g)->masks; };
                  const auto on = [](const Nodes& of, BehaviorId id) { return of.find(id)->bits.active.on(); };
                  n.kept(p.g)->bits.set_active(true);
                  n.kept(b)->bits.set_active(true);
                  n.kept(p.a)->bits.set_waiting(true);
                  RECK2_CHECK(t, n.node(p.g)->flags == behavior_flags::Active && n.node(b)->flags == 0);
                  RECK2_CHECK(t, masks(n).active == 0b10 && masks(n).waiting == 0b01);
                  RECK2_CHECK(t, n.find(b)->flags() == behavior_flags::Active);

                  move_sub_behavior(p.m, p.g, 1, 0);
                  n.level(p.m, p.g);
                  RECK2_CHECK(t, masks(n).active == 0b01 && masks(n).waiting == 0b10 && on(n, b) && !on(n, p.a));

                  const Nodes::Placed placed[] = {{n.kept(p.g), 8}};
                  n.pack(placed, 8 + NodeRecord::bytes(n.node(p.g)->shape));
                  n.kept(p.a)->bits.set_active(true);
                  RECK2_CHECK(t, masks(n).active == 0b11);
                  const Nodes copy(n);
                  n.kept(p.a)->bits.set_active(false);
                  RECK2_CHECK(t, on(copy, p.a) && masks(copy).active == 0b11 && !on(n, p.a));

                  const PrototypeId kind = p.m.add_prototype({3, 4}, 1);
                  std::vector<BehaviorId> more;
                  for (int i = 0; i < 68; ++i)
                      more.push_back(p.m.add_block(p.g, kind, "More"));
                  n.level(p.m);
                  n.kept(more.back())->bits.set_active(true);
                  const std::uint64_t sixth = std::uint64_t{1} << 5;
                  RECK2_CHECK(t, n.node(p.g)->shape.masks == 2 && n.find(p.g)->masks[1].active == sixth);
                  RECK2_CHECK(t, on(n, b) && n.find(p.a)->bits.waiting.on() && n.node(more[0])->shape.masks == 0);

                  remove_sub_behavior(p.m, p.g, b);
                  n.level(p.m, p.g);
                  RECK2_CHECK(t, on(n, b) && n.node(b)->flags == behavior_flags::Active && masks(n).waiting == 0b01);
                  p.m.free_entry(p.a);
                  n.remove(p.a);
                  RECK2_CHECK(t, masks(n).waiting == 0 && n.find(p.g)->masks[1].active == sixth >> 2);
                  p.m.free_entry(p.g);
                  n.level(p.m);
                  RECK2_CHECK(t, on(n, more.back()));
              });

    suite.run("an edit of a list moves the words and says whose place changed; a value stays where it is",
              [](reck2::test::Suite& t) {
                  Graph p;
                  Nodes n;
                  n.level(p.m);
                  n.resize(p.local, 4);
                  const std::uint8_t* const bytes = n.value(p.local)->data();
                  n.kept(p.a)->bits.set_active(true);
                  n.kept(p.out)->set(true);

                  const IoId more = p.m.add_input(p.a, "More");
                  n.add(p.m, more);
                  n.kept(more)->set(true);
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
                  RECK2_CHECK(t, n.find(p.a)->flags() == behavior_flags::Active && n.node(p.a)->shape.inputs == 2);
                  RECK2_CHECK(t, *n.port(p.in) == 0 && *n.port(more) == PortActive && *n.port(p.out) == PortActive);
                  RECK2_CHECK(t, n.port(more) == n.find(p.a)->port(0) + 1 && !n.alone(more));
                  RECK2_CHECK(t, n.value(p.local)->data() == bytes);
              });

    suite.run("a port and a link that leave their list keep their state in a place of their own",
              [](reck2::test::Suite& t) {
                  Graph p;
                  Nodes n;
                  n.level(p.m);
                  n.kept(p.in)->set(true);
                  n.kept(p.link)->set_left(7);
        n.kept(p.link)->wait(true);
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
                  n.kept(p.out)->set(true);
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
                  n.resize(p.local, 4);
                  const std::uint8_t* const bytes = n.value(p.local)->data();
                  n.kept(p.out)->set(true);
                  n.kept(p.link)->set_left(7);
        n.kept(p.link)->wait(true);
                  Node& g = *n.kept(p.g);
                  Node& a = *n.kept(p.a);
                  const std::uint32_t second = 16 + static_cast<std::uint32_t>(NodeRecord::bytes(g.record->shape));
                  struct : Follower {
                      std::size_t told = 0;
                      void moved(std::span<const Ref> entries) override { told += entries.size(); }
                  } follower;
                  n.follow(follower);
                  const Nodes::Placed placed[] = {{&g, 16}, {&a, second}};
                  const Block block = n.pack(placed, second + NodeRecord::bytes(a.record->shape));
                  RECK2_CHECK(t, follower.told == 5);  // two records, two ports, a link
                  RECK2_CHECK(t, reinterpret_cast<const std::byte*>(a.record) == block.get() + second);
                  RECK2_CHECK(t, n.port(p.out) == a.record->outputs() && *n.port(p.out) == PortActive);
                  RECK2_CHECK(t, n.countdown(p.link) == g.record->countdowns() && n.countdown(p.link)->left == 7);

                  p.m.add_input(p.a, "More");
                  n.level(p.m);
                  RECK2_CHECK(t, g.memory == block && a.memory != block && *n.port(p.out) == PortActive);
                  RECK2_CHECK(t, n.value(p.local)->data() == bytes);
              });

    suite.run("values of a fixed size lie side by side and stay there; others lie elsewhere",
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
                  const auto at = [&n](ParamId p) { return n.value(p)->data(); };
                  const ParamId a = made(4, true);
                  const ParamId b = made(4, true);
                  const ParamId vector = made(12, true);
                  const ParamId text = made(4, false);
                  RECK2_CHECK(t, at(b) == at(a) + 4 && at(vector) == at(a) + 16);
                  RECK2_CHECK(t, &reck2::state::marks_of(at(text)) != &reck2::state::marks_of(at(a)));
                  const std::uint8_t* const place = at(b);
                  reck2::state::write(place, 7);
                  for (int i = 0; i < 70000; ++i)
                      made(16, true);  // more than a chunk
                  RECK2_CHECK(t, at(b) == place && *place == 7);

                  m.free_entry(a);
                  const std::uint8_t* const freed = at(vector);
                  n.remove(a);
                  m.free_entry(vector);
                  n.remove(vector);
                  RECK2_CHECK(t, freed[4] == reck2::state::FreedByte);
                  const ParamId next = made(12, true);
                  RECK2_CHECK(t, at(next) == freed && freed[4] == 0);
              });

    suite.run("a copy has the same state in other places", [](reck2::test::Suite& t) {
        Graph p;
        Nodes n;
        n.level(p.m);
        n.kept(p.out)->set(true);
        n.kept(p.link)->set_left(5);
        n.kept(p.link)->wait(true);
        n.resize(p.local, 2);
        reck2::state::write(n.value(p.local)->data() + 1, 9);
        const Nodes copy(n);
        RECK2_CHECK(t, copy.port(p.out) != n.port(p.out) && *copy.port(p.out) == PortActive);
        RECK2_CHECK(t, copy.port(p.out) == copy.find(p.a)->output(0) && copy.countdown(p.link)->left == 5);
        RECK2_CHECK(t, copy.value(p.local)->data() != n.value(p.local)->data() && copy.value(p.local)->data()[1] == 9);
    });

    suite.run("a record in which not every address would lead to its marks is refused, and the old one stays",
              [](reck2::test::Suite& t) {
                  Graph p;
                  Nodes n;
                  n.level(p.m);
                  n.kept(p.out)->set(true);
                  for (std::size_t i = 0; i < reck2::state::Heap::Most / sizeof(std::uint32_t); ++i)
                      p.m.add_output(p.a, "");
                  bool refused = false;
                  try {
                      n.level(p.m);
                  } catch (const std::length_error&) {
                      refused = true;
                  }
                  RECK2_CHECK(t, refused && n.node(p.a)->shape == (NodeShape{1, 1, 0, 1}));
                  RECK2_CHECK(t, n.port(p.out) == n.find(p.a)->output(0) && *n.port(p.out) == PortActive);
              });

    return suite.finish();
}
