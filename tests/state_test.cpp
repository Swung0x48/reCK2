#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "reck2/interp/interpreter.hpp"
#include "reck2/lean/cache.hpp"
#include "reck2/vm/graph_driver.hpp"
#include "reck2/program/classes.hpp"
#include "reck2/program/edit.hpp"
#include "reck2/program/flags.hpp"
#include "reck2/program/program.hpp"
#include "reck2/state/edits.hpp"
#include "reck2/state/mirror.hpp"
#include "reck2/state/store.hpp"
#include "reck2/state/world.hpp"
#include "reck2/value/types.hpp"
#include "test.hpp"

using namespace reck2::program;
using namespace reck2::state;

namespace {

constexpr Guid Float{0x47884c3f, 0x432c2c20};
constexpr Guid Angle{0x11223344, 0x55667788};
constexpr Guid Int{0x5a5716fd, 0x44e276d7};
constexpr Guid Entity{0x5b8a05d5, 0x31ea28d4};
constexpr Guid Str{0x6e2c6a7e, 0x2a5a1f49};
constexpr Guid OpGuid{0x1a2b3c4d, 0x00000001};
constexpr Guid AddGuid{0x5e6f7081, 0x00000003};
constexpr std::uint32_t Owner = 12;
constexpr std::uint32_t Owner2 = 13;

using Bytes = std::vector<std::uint8_t>;

//   graph "G": in, out, local "count", input param "limit"
//     block "A": in, out0, out1, output param "r", target param
//     graph "S": in, local "me" (myself), child A again and S itself
//     link G.in -> A.in, link A.out1 -> S.in (delay 3); operation "add"
struct Example {
    Module m;
    BehaviorId g, a, s;
    IoId g_in, g_out, a_in, a_out0, a_out1, s_in;
    ParamId count, r, me;
    ParamInId limit, target;
    LinkId first, delayed;
    OperationId add;

    Example() {
        m.declare_object(Owner, WorldObject{33, Float});
        g = m.add_graph({}, "G");
        m.behavior_mut(g)->owner_object = Owner;
        g_in = m.add_input(g, "In");
        g_out = m.add_output(g, "Out");
        count = m.add_local_param(g, Float, "count");
        limit = m.add_input_param(g, Float, "limit");

        a = m.add_block(g, m.add_prototype(OpGuid, 1), "A");
        a_in = m.add_input(a, "In");
        a_out0 = m.add_output(a, "Out 0");
        a_out1 = m.add_output(a, "Out 1");
        r = m.add_output_param(a, Str, "r");
        target = m.add_target_param(a, Float, "target");

        s = m.add_graph(g, "S");
        m.behavior_mut(s)->owner_object = Owner;
        s_in = m.add_input(s, "In");
        me = m.add_local_param(s, Float, "me");
        m.param_mut(me)->object_flags |= object_flags::ParamThis;
        m.behavior_mut(s)->children = {a, s};  // reached again: walked once

        first = m.add_link(g, g_in, a_in, 0);
        delayed = m.add_link(g, a_out1, s_in, 3);
        add = m.add_operation(g, AddGuid, Float, Float, Float);
    }

    // Floats start as four zero bytes, the string as "ab\0".
    InitialValue init(ParamId, const Param& p) const {
        if (p.type == Str)
            return {{'a', 'b', 0}};
        return {{0, 0, 0, 0}};
    }
};

// Types for the SetType rule: Angle derives from Float; Int is unrelated;
// Entity is an object type of class CK3dEntity derived from Float, so that
// only the class decides between the two of them.
reck2::value::TypeRegistry types() {
    using reck2::value::CopyKind;
    reck2::value::TypeRegistry reg;
    reg.add_type({Float, {}, 4, CopyKind::Dword, {}});
    reg.add_type({Angle, Float, 4, CopyKind::Dword, {}});
    reg.add_type({Int, {}, 4, CopyKind::Dword, {}});
    reg.add_type({Entity, Float, 4, CopyKind::Dword, {}, class_id::Entity3d});
    return reg;
}

Bytes u32(std::uint32_t v) {
    return {static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v >> 8), static_cast<std::uint8_t>(v >> 16),
            static_cast<std::uint8_t>(v >> 24)};
}

Bytes cat(Bytes a, const Bytes& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

}  // namespace

int main() {
    reck2::test::Suite suite;

    suite.run("mirror order: per behaviour, then the graph part, then children once each (8.2)",
              [](reck2::test::Suite& t) {
                  Example e;
                  const Operation& op = *e.m.operation(e.add);
                  const std::vector<ItemRef> expect = {
                      {ItemKind::BehaviorFlags, e.g, e.g},
                      {ItemKind::InputIo, e.g_in, e.g},
                      {ItemKind::OutputIo, e.g_out, e.g},
                      {ItemKind::LocalParam, e.count, e.g},
                      {ItemKind::InputParam, e.limit, e.g},
                      {ItemKind::Link, e.first, e.g},
                      {ItemKind::Link, e.delayed, e.g},
                      {ItemKind::GraphBookkeeping, e.g, e.g},
                      {ItemKind::OperationOutput, op.out, e.g},
                      {ItemKind::OperationInput, op.in1, e.g},
                      {ItemKind::OperationInput, op.in2, e.g},
                      // A: a function block, so no graph part.
                      {ItemKind::BehaviorFlags, e.a, e.a},
                      {ItemKind::InputIo, e.a_in, e.a},
                      {ItemKind::OutputIo, e.a_out0, e.a},
                      {ItemKind::OutputIo, e.a_out1, e.a},
                      {ItemKind::OutputParam, e.r, e.a},
                      {ItemKind::TargetParam, e.target, e.a},
                      // S: its children A and S were reached before.
                      {ItemKind::BehaviorFlags, e.s, e.s},
                      {ItemKind::InputIo, e.s_in, e.s},
                      {ItemKind::LocalParam, e.me, e.s},
                      {ItemKind::GraphBookkeeping, e.s, e.s},
                  };
                  RECK2_CHECK(t, walk(e.m, e.g) == expect);
              });

    suite.run("mirror content: initial state, then each kind of state written", [](reck2::test::Suite& t) {
        Example e;
        Store store;
        const ParamInit init = [&e](ParamId id, const Param& p) { return e.init(id, p); };
        if (!RECK2_CHECK(t, store.add_script(e.m, e.g, init)))
            return;
        RECK2_CHECK(t, !store.add_script(e.m, e.g, init));
        RECK2_CHECK(t, !store.add_script(e.m, e.a, init));  // not a root

        std::optional<std::vector<Item>> before = mirror(e.m, store, e.g);
        if (!RECK2_CHECK(t, before && before->size() == 21))
            return;
        const std::vector<Item>& b = *before;
        RECK2_CHECK(t, b[0].value == u32(0));
        RECK2_CHECK(t, b[3].value == cat(u32(0), Bytes{0, 0, 0, 0}));
        RECK2_CHECK(t, b[5].value == (Bytes{1, 0, 0, 0, 0, 0, 0, 0, 0, 0}));  // countdown 1 (constructor)
        RECK2_CHECK(t, b[7].value == cat(u32(0), u32(0)));
        RECK2_CHECK(t, b[15].value == cat(u32(0), Bytes{'a', 'b', 0}));
        RECK2_CHECK(t, b[19].value == cat(u32(0), u32(Owner)));  // myself local holds the owner's CK_ID

        // A run's worth of state: A active and queued, its out1 active, the
        // delay-3 link in flight, A's string grown, A's target disabled.
        store.modify_flags(e.a, behavior_flags::Active | behavior_flags::Reserved0, 0);
        store.set_io(e.a_out1, object_flags::IoActive);
        *store.link(e.delayed) = LinkState{2, link_old_flags::InDelayedList | link_old_flags::TriggeredThisFrame, 0};
        store.behavior(e.g)->delayed = {e.delayed};
        store.behavior(e.g)->stack = {e.a};
        const Bytes text{'a', 'b', 'c', 'd', 0};
        RECK2_CHECK(t, store.set_value_raw(e.r, text));
        *store.param_in(e.target) = object_flags::ParamDisabled;
        const Bytes wide{0, 0, 0x80, 0x3f, 9, 8};  // a value can change size
        RECK2_CHECK(t, store.set_value_raw(e.count, wide));

        std::optional<std::vector<Item>> after = mirror(e.m, store, e.g);
        if (!RECK2_CHECK(t, after && after->size() == 21))
            return;
        const std::vector<Item>& a = *after;
        RECK2_CHECK(t, a[3].value == cat(u32(0), wide));
        RECK2_CHECK(t, a[19].value == b[19].value);
        RECK2_CHECK(t, a[6].value == (Bytes{2, 0, 3, 0, 0, 0, 0, 0, 0, 0}));
        // Delayed list and stack as positions: link 1 of G, child 0 of G.
        RECK2_CHECK(t, a[7].value == cat(cat(u32(1), u32(1)), cat(u32(1), u32(0))));
        RECK2_CHECK(t, a[11].value == u32(behavior_flags::Active | behavior_flags::Reserved0));
        RECK2_CHECK(t, a[14].value == u32(object_flags::IoActive));
        RECK2_CHECK(t, a[15].value == cat(u32(0), text));
        RECK2_CHECK(t, a[16].value == u32(object_flags::ParamDisabled));
        int changed = 0;
        for (std::size_t i = 0; i < a.size(); ++i)
            changed += a[i].value != b[i].value;
        RECK2_CHECK(t, changed == 7);
    });

    suite.run("load_item undoes the item encoding; malformed values are refused", [](reck2::test::Suite& t) {
        Example e;
        Store from;
        Store to;
        if (!RECK2_CHECK(t, from.add_script(e.m, e.g) && to.add_script(e.m, e.g)))
            return;
        from.behavior(e.a)->flags() = behavior_flags::Active | behavior_flags::Reserved0;
        *from.link(e.delayed) = LinkState{-2, link_old_flags::InDelayedList, object_flags::LinkActivatedLastFrame};
        from.behavior(e.g)->delayed = {e.delayed};
        from.behavior(e.g)->stack = {e.s, e.a};
        RECK2_CHECK(t, from.set_value_raw(e.r, Bytes{'x', 'y', 'z', 0}));
        *from.param_flags(e.r) = object_flags::ParamDisabled;
        const std::vector<ItemRef> items = walk(e.m, e.g);
        const std::vector<Item> want = *mirror(e.m, from, e.g);
        bool all = true;
        for (std::size_t i = 0; i < items.size(); ++i)
            all = load_item(e.m, to, items[i], want[i].value) && all;
        RECK2_CHECK(t, all);
        RECK2_CHECK(t, mirror(e.m, to, e.g) == want);

        const ItemRef& g_flags = items[0];
        const ItemRef& book = items[7];
        RECK2_CHECK(t, !load_item(e.m, to, g_flags, u32(behavior_flags::Script)));  // a program bit
        RECK2_CHECK(t, !load_item(e.m, to, g_flags, Bytes{1, 0, 0}));              // too short
        RECK2_CHECK(t, !load_item(e.m, to, g_flags, Bytes{}));                     // the entry has state
        RECK2_CHECK(t, !load_item(e.m, to, book, cat(cat(u32(1), u32(7)), u32(0))));  // no link 7 in G
        RECK2_CHECK(t, mirror(e.m, to, e.g) == want);
    });

    suite.run("copy, compare and restore a store; a copy with other entries is refused", [](reck2::test::Suite& t) {
        Example e;
        Store store;
        if (!RECK2_CHECK(t, store.add_script(e.m, e.g)))
            return;
        const Store fresh = store;
        store.modify_flags(e.s, behavior_flags::Active, 0);
        *store.link(e.first) = LinkState{1, link_old_flags::TriggeredThisFrame, 0};
        RECK2_CHECK(t, store.set_value_raw(e.r, Bytes{'x', 0}));
        RECK2_CHECK(t, !(store == fresh));
        RECK2_CHECK(t, store.restore(fresh));
        RECK2_CHECK(t, store == fresh);
        RECK2_CHECK(t, mirror(e.m, store, e.g) == mirror(e.m, fresh, e.g));

        const Store before = store;
        e.m.add_input(e.a, "In 2");  // an edit: one more entry
        store.sync(e.m);
        RECK2_CHECK(t, !store.restore(before));
        RECK2_CHECK(t, mirror(e.m, store, e.g)->size() == 22);  // the store follows the edit
    });

    suite.run("a new entry gets its initial state at sync; a reused number is a new entry", [](reck2::test::Suite& t) {
        Example e;
        Store store;
        const ParamInit init = [&e](ParamId id, const Param& p) { return e.init(id, p); };
        if (!RECK2_CHECK(t, store.add_script(e.m, e.g, init)))
            return;
        store.set_io(e.a_out0, object_flags::IoActive);
        const IoId old = e.a_out0;
        e.m.behavior_mut(e.a)->outputs.erase(e.m.behavior_mut(e.a)->outputs.begin());
        e.m.free_entry(old);
        const IoId out = e.m.add_output(e.a, "Out 2");  // takes the freed number
        const LinkId l = e.m.add_link(e.g, e.a_out1, e.g_out, 2);
        const ParamId local = e.m.add_local_param(e.a, Float, "x");
        RECK2_CHECK(t, out.index == old.index && out.generation != old.generation);
        RECK2_CHECK(t, store.io(out) == nullptr);  // not synced yet
        store.sync(e.m, init);
        RECK2_CHECK(t, store.io(old) == nullptr);
        RECK2_CHECK(t, store.io(out) && *store.io(out) == 0);  // constructor state, not the old IO's
        RECK2_CHECK(t, store.link(l) && store.link(l)->state() == LinkState{});  // countdown 1, not the delay
        RECK2_CHECK(t, store.value(local) && Bytes(store.value(local)->begin(), store.value(local)->end()) == Bytes(4, 0));
        RECK2_CHECK(t, store.behavior(e.a) && store.behavior(e.a)->flags() == 0);
    });

    suite.run("addresses: a value and a name stay where they are", [](reck2::test::Suite& t) {
        Example e;
        Store store;
        const ParamInit init = [&e](ParamId id, const Param& p) { return e.init(id, p); };
        if (!RECK2_CHECK(t, store.add_script(e.m, e.g, init)))
            return;
        // A short name: it sits inside the string object in a typical
        // library, so moving the entry would move its characters.
        const char* name = e.m.io(e.a_in)->name->data();
        const std::uint8_t* value = store.value(e.count)->data();
        // Records themselves: these stay because the store's records do not
        // move (a value's bytes would stay even if they did).
        const reck2::state::LinkRecord* link = store.link(e.first);
        const std::uint32_t* io = store.io(e.a_in);
        const Store copy = store;

        const BehaviorId h = e.m.add_graph({}, "H");
        for (int i = 0; i < 2000; ++i) {
            e.m.add_input(h, "i");
            e.m.add_local_param(h, Float, "p");
        }
        store.sync(e.m, init);
        RECK2_CHECK(t, store.add_script(e.m, h, init));  // another script
        RECK2_CHECK(t, store.set_value_raw(e.count, Bytes{1, 2, 3, 4}));  // same size
        RECK2_CHECK(t, e.m.io(e.a_in)->name->data() == name);
        RECK2_CHECK(t, store.value(e.count)->data() == value);
        RECK2_CHECK(t, store.link(e.first) == link && store.io(e.a_in) == io);

        const Store later = store;
        RECK2_CHECK(t, store.restore(later));  // the same size: in place
        RECK2_CHECK(t, store.value(e.count)->data() == value);
        RECK2_CHECK(t, !store.restore(copy));  // other entries since
        RECK2_CHECK(t, store.value(e.count)->data() == value);
    });

    suite.run("the world area: three states, a class and name that stay, rows that stay where they are, restore",
              [](reck2::test::Suite& t) {
                  Store store;
                  World& w = store.world();
                  ObjectRow ball{true, class_id::BeObject, "Ball", 1, {40, 41}};
                  RECK2_CHECK(t, w.empty() && w.object(7) == nullptr);  // unknown
                  RECK2_CHECK(t, !w.set_object(0, ball));               // CK_ID 0 takes no record
                  RECK2_CHECK(t, w.set_object(7, ball) && w.set_object(8, ObjectRow{}));
                  RECK2_CHECK(t, w.object(7)->exists && w.object(8) && !w.object(8)->exists);  // known, known absent
                  ObjectRow other = ball;
                  other.class_id = class_id::Group;
                  RECK2_CHECK(t, !w.set_object(7, other));
                  other = ball;
                  other.name.reset();  // NULL is not "Ball"
                  RECK2_CHECK(t, !w.set_object(7, other));

                  const ObjectRow* row = w.object(7);
                  const char* name = row->name->c_str();  // short: inside the string object
                  for (std::uint32_t id = 100; id < 2100; ++id)
                      w.set_object(id, ball);
                  RECK2_CHECK(t, w.object(7) == row && row->name->c_str() == name);
                  EntityRow frame;
                  frame.world.m[3][0] = 1;
                  RECK2_CHECK(t, !w.set_entity(8, frame) && w.set_entity(7, frame));  // 8 is known absent
                  const EntityRow* entity = w.entity(7);

                  const Store saved = store;
                  w.entity(7)->world.m[3][0] = 2;
                  ball.object_flags = 5;
                  ball.scripts = {41};
                  RECK2_CHECK(t, w.set_object(7, ball) && w.set_object(7, ObjectRow{}));  // then deleted
                  RECK2_CHECK(t, !row->exists && row->class_id == class_id::BeObject && row->name == "Ball");
                  RECK2_CHECK(t, !(store == saved));
                  RECK2_CHECK(t, store.restore(saved) && store == saved);
                  RECK2_CHECK(t, w.object(7) == row && row->name->c_str() == name && row->exists);
                  RECK2_CHECK(t, w.entity(7) == entity && entity->world.m[3][0] == 1);
                  w.entity(7)->moveable_flags |= UnmodelledMoveableFlags;  // HASMOVED, RESERVED2: not compared
                  RECK2_CHECK(t, store == saved);

                  w.set_object(7, ball);
                  RECK2_CHECK(t, w.set_object(3000, ball) && !store.restore(saved));  // another CK_ID since
                  RECK2_CHECK(t, row->object_flags == 5);
              });

    suite.run("the world area's groups and arrays: an array owns its texts, == compares them, restore keeps the cells",
              [](reck2::test::Suite& t) {
                  Store store;
                  World& w = store.world();
                  const ObjectRow thing{true, class_id::BeObject, "Thing", 1, {}};
                  RECK2_CHECK(t, w.set_object(5, thing) && w.set_object(6, thing));
                  RECK2_CHECK(t, w.set_group(5, {{6, 5}}) && !w.set_group(7, {}));  // 7 is unknown
                  ArrayRow a;
                  a.column_types = {StringColumn};
                  a.cells = {{0}};
                  a.texts = {{"abc"}};
                  RECK2_CHECK(t, w.set_array(6, a));
                  std::uintptr_t* cell = &w.array(6)->cells[0][0];
                  const auto text = [](std::uintptr_t word) {
                      return std::string_view(reinterpret_cast<const char*>(word));
                  };
                  RECK2_CHECK(t, text(*cell) == "abc");

                  // The copy's word points at its own text, not at the one
                  // written over here.
                  Store saved = store;
                  w.array(6)->set_text(0, 0, "xyz");
                  w.group(5)->members = {5, 6};
                  RECK2_CHECK(t, text(saved.world().array(6)->cells[0][0]) == "abc" && !(store == saved));
                  RECK2_CHECK(t, store.restore(saved) && store == saved);
                  RECK2_CHECK(t, *cell != saved.world().array(6)->cells[0][0]);
                  RECK2_CHECK(t, &w.array(6)->cells[0][0] == cell && text(*cell) == "abc");
                  RECK2_CHECK(t, (w.group(5)->members == std::vector<std::uint32_t>{6, 5}));

                  // "" is not NULL.
                  w.array(6)->set_text(0, 0, "");
                  const Store empty = store;
                  w.array(6)->set_text(0, 0, std::nullopt);
                  RECK2_CHECK(t, *cell == 0 && !(store == empty));
              });

    suite.run("AddSubBehaviorLink clears IN_DELAYED_LIST, also on a listed link", [](reck2::test::Suite& t) {
        Example e;
        Store store;
        if (!RECK2_CHECK(t, store.add_script(e.m, e.g)))
            return;
        *store.link(e.first) = LinkState{1, link_old_flags::InDelayedList | link_old_flags::TriggeredThisFrame, 0};
        RECK2_CHECK(t, reck2::state::add_sub_behavior_link(e.m, store, e.g, e.first));  // already in G
        RECK2_CHECK(t, store.link(e.first)->state().old_flags == link_old_flags::TriggeredThisFrame);
        *store.link(e.first) = LinkState{1, link_old_flags::InDelayedList, 0};
        RECK2_CHECK(t, !reck2::state::add_sub_behavior_link(e.m, store, e.a, e.first));  // not a graph
        RECK2_CHECK(t, store.link(e.first)->state().old_flags == link_old_flags::InDelayedList);
    });

    suite.run("RemoveSubBehaviorLink takes the link out of the delayed list; the link keeps its bit",
              [](reck2::test::Suite& t) {
                  Example e;
                  Store store;
                  if (!RECK2_CHECK(t, store.add_script(e.m, e.g)))
                      return;
                  *store.link(e.delayed) = LinkState{2, link_old_flags::InDelayedList, 0};
                  store.behavior(e.g)->delayed = {e.delayed, e.first, e.delayed};
                  RECK2_CHECK(t, reck2::state::remove_sub_behavior_link(e.m, store, e.g, e.delayed) == e.delayed);
                  RECK2_CHECK(t, (store.behavior(e.g)->delayed == std::vector<LinkId>{e.first, e.delayed}));
                  // Back with the program edit alone, the bit shows.
                  reck2::program::add_sub_behavior_link(e.m, e.g, e.delayed);
                  store.sync(e.m);
                  RECK2_CHECK(t, store.link(e.delayed)->state().old_flags == link_old_flags::InDelayedList);
                  RECK2_CHECK(t, reck2::state::remove_sub_behavior_link(e.m, store, e.g, std::size_t{1}) == e.delayed);
                  RECK2_CHECK(t, store.behavior(e.g)->delayed == std::vector<LinkId>{e.first});
              });

    suite.run("a destroyed link in flight stays in the delayed list as a stale handle; the scheduler drops it",
              [](reck2::test::Suite& t) {
                  Example e;
                  Store store;
                  if (!RECK2_CHECK(t, store.add_script(e.m, e.g)))
                      return;
                  // G.in -> A.in starts at an IO of G, so PreDelete takes it out of G's links.
                  *store.link(e.first) = LinkState{2, link_old_flags::InDelayedList, 0};
                  store.behavior(e.g)->delayed = {e.first};
                  const Ref gone[] = {e.first};
                  destroy(e.m, gone, true);
                  store.sync(e.m);
                  RECK2_CHECK(t, e.m.behavior(e.g)->links == std::vector<LinkId>{e.delayed});
                  RECK2_CHECK(t, store.behavior(e.g)->delayed == std::vector<LinkId>{e.first});
                  const std::optional<std::vector<Item>> items = mirror(e.m, store, e.g);
                  if (!RECK2_CHECK(t, items && (*items)[6].kind == ItemKind::GraphBookkeeping))
                      return;
                  RECK2_CHECK(t, (*items)[6].value == cat(cat(u32(1), u32(0xFFFFFFFF)), u32(0)));

                  const reck2::value::TypeRegistry reg;
                  reck2::interp::KernelRegistry kernels;
                  reck2::interp::Interpreter in(e.m, store, reg, kernels);
                  reck2::lean::Cache cache;
                  const reck2::vm::GraphDriver lean(e.m, in, cache);
                  in.execute(e.g);  // CheckBehaviorActivity at the end
                  store.look(e.g);
                  RECK2_CHECK(t, store.behavior(e.g)->delayed.empty());
              });

    suite.run("SetType keeps a compatible value, resets another, ignores an unknown type", [](reck2::test::Suite& t) {
        Example e;
        Store store;
        const reck2::value::TypeRegistry reg = types();
        if (!RECK2_CHECK(t, store.add_script(e.m, e.g)))
            return;
        const Bytes one{0, 0, 0x80, 0x3f};
        const auto value = [&] { return Bytes(store.value(e.count)->begin(), store.value(e.count)->end()); };
        store.set_value_raw(e.count, one);
        RECK2_CHECK(t, reck2::state::set_param_type(e.m, store, reg, e.count, Angle));  // derived: kept
        RECK2_CHECK(t, e.m.param(e.count)->type == Angle && value() == one);
        RECK2_CHECK(t, reck2::state::set_param_type(e.m, store, reg, e.count, Int));  // unrelated: reset
        RECK2_CHECK(t, e.m.param(e.count)->type == Int && value() == Bytes(4, 0));
        store.set_value_raw(e.count, one);
        RECK2_CHECK(t, reck2::state::set_param_type(e.m, store, reg, e.count, Str));  // not registered: nothing
        RECK2_CHECK(t, e.m.param(e.count)->type == Int && value() == one);
        // Float and Entity are derived one from the other, so the old class
        // decides: Float's is 0, Entity's (CK3dEntity) is no child of 0.
        RECK2_CHECK(t, reck2::state::set_param_type(e.m, store, reg, e.count, Float));
        store.set_value_raw(e.count, one);
        RECK2_CHECK(t, reck2::state::set_param_type(e.m, store, reg, e.count, Entity));  // old class 0: kept
        RECK2_CHECK(t, value() == one);
        RECK2_CHECK(t, reck2::state::set_param_type(e.m, store, reg, e.count, Float));  // class 33 is no child of 0: reset
        RECK2_CHECK(t, value() == Bytes(4, 0));
    });

    suite.run("CKParameterIn::SetType with UpdateSource retypes the parent's local as SetType does",
              [](reck2::test::Suite& t) {
                  Example e;
                  Store store;
                  const reck2::value::TypeRegistry reg = types();
                  if (!RECK2_CHECK(t, store.add_script(e.m, e.g)))
                      return;
                  e.m.param_in_mut(e.target)->source = e.count;  // A's input reads G's local directly
                  const Bytes one{0, 0, 0x80, 0x3f};
                  const auto value = [&] { return Bytes(store.value(e.count)->begin(), store.value(e.count)->end()); };
                  store.set_value_raw(e.count, one);
                  RECK2_CHECK(t, reck2::state::set_param_in_type(e.m, store, reg, e.target, Angle, true, std::nullopt));
                  RECK2_CHECK(t, e.m.param(e.count)->type == Angle && value() == one);  // derived: kept
                  RECK2_CHECK(t, reck2::state::set_param_in_type(e.m, store, reg, e.target, Int, true, std::nullopt));
                  RECK2_CHECK(t, e.m.param(e.count)->type == Int && value() == Bytes(4, 0));  // unrelated: reset
                  store.set_value_raw(e.count, one);
                  RECK2_CHECK(t, reck2::state::set_param_in_type(e.m, store, reg, e.target, Str, true, std::nullopt));
                  RECK2_CHECK(t, e.m.param_in(e.target)->type == Str);  // the input takes any type
                  RECK2_CHECK(t, e.m.param(e.count)->type == Int && value() == one);  // not registered: nothing
              });

    suite.run("SetOwner and SetAsMyselfParameter write the owner's CK_ID into a myself local",
              [](reck2::test::Suite& t) {
                  Example e;
                  e.m.declare_object(Owner2, WorldObject{33, Float});
                  Store store;
                  const reck2::value::TypeRegistry reg = types();
                  const ParamInit init = [&e](ParamId id, const Param& p) { return e.init(id, p); };
                  const ParamId plain = e.m.add_local_param(e.s, Int, "plain");
                  if (!RECK2_CHECK(t, store.add_script(e.m, e.g, init)))
                      return;
                  const auto value = [&](ParamId p) { return Bytes(store.value(p)->begin(), store.value(p)->end()); };
                  RECK2_CHECK(t, value(e.me) == u32(Owner));

                  // The owner does not change: CK does not touch the locals.
                  store.set_value_raw(e.me, u32(99));
                  RECK2_CHECK(t, reck2::state::set_owner(e.m, store, reg, e.g, Owner));
                  RECK2_CHECK(t, value(e.me) == u32(99));
                  RECK2_CHECK(t, reck2::state::set_owner(e.m, store, reg, e.g, Owner2));  // reaches S
                  RECK2_CHECK(t, value(e.me) == u32(Owner2));

                  // SetType to the object's type (Int -> Float resets), then the CK_ID.
                  store.set_value_raw(plain, Bytes{9, 9, 9, 9});
                  RECK2_CHECK(t, reck2::state::set_as_myself_parameter(e.m, store, reg, plain, true));
                  RECK2_CHECK(t, e.m.param(plain)->type == Float && value(plain) == u32(Owner2));

                  // A local's SetOwner rewrites every time, also for the same owner.
                  store.set_value_raw(e.me, u32(99));
                  RECK2_CHECK(t, reck2::state::set_param_owner(e.m, store, reg, e.me, e.s));
                  RECK2_CHECK(t, value(e.me) == u32(Owner2));
              });

    suite.run("an entry in two roots has one state; empty and stale positions have no value; entries outside every walk "
              "have state but no mirror lists them",
              [](reck2::test::Suite& t) {
                  Example e;
                  const BehaviorId h = e.m.add_graph({}, "H");
                  e.m.behavior_mut(h)->children = {e.a};  // A sits in G and in H
                  e.m.behavior_mut(h)->inputs = {IoId{}};
                  const IoId gone = e.m.add_input(h, "gone");
                  e.m.free_entry(gone);
                  // Taken out of G's list but still in A.out0's (RemoveSubBehaviorLink).
                  const LinkId loose = e.m.add_link(e.g, e.a_out0, e.g_out, 0);
                  e.m.behavior_mut(e.g)->links.pop_back();
                  // A parameter handle in H's operations list: not an operation.
                  const ParamId stray = e.m.add_local_param(e.m.add_graph({}, "Q"), Float, "stray");
                  e.m.behavior_mut(h)->operations = {OperationId{stray.index, stray.generation}};
                  Store store;
                  if (!RECK2_CHECK(t, store.add_script(e.m, e.g) && store.add_script(e.m, h)))
                      return;
                  store.modify_flags(e.a, behavior_flags::Active, 0);
                  const std::optional<std::vector<Item>> mh = mirror(e.m, store, h);
                  if (!RECK2_CHECK(t, mh && mh->size() == 13))
                      return;
                  RECK2_CHECK(t, (*mh)[1].value.empty() && (*mh)[2].value.empty());  // empty, stale
                  RECK2_CHECK(t, (*mh)[4].kind == ItemKind::OperationOutput && !(*mh)[4].entry);
                  RECK2_CHECK(t, !(*mh)[5].entry && !(*mh)[6].entry && store.param(stray) != nullptr);
                  RECK2_CHECK(t, (*mh)[7].kind == ItemKind::BehaviorFlags && (*mh)[7].entry == Ref(e.a));
                  RECK2_CHECK(t, (*mh)[7].value == u32(behavior_flags::Active));
                  RECK2_CHECK(t, store.link(loose) && store.link(loose)->down().left == 1);  // outside every walk
                  RECK2_CHECK(t, mirror(e.m, store, e.g)->size() == 21);

                  // A behaviour whose parent was freed is a root (CKBehavior::GetParent gives NULL).
                  const BehaviorId p = e.m.add_graph({}, "P");
                  const BehaviorId c = e.m.add_graph(p, "C");
                  e.m.free_entry(p);
                  RECK2_CHECK(t, e.m.root_of(c) == c && store.add_script(e.m, c));
                  // A parent cycle or a self-parent: GetParent is non-NULL, so no root.
                  const BehaviorId x = e.m.add_graph({}, "X");
                  const BehaviorId y = e.m.add_graph(x, "Y");
                  e.m.behavior_mut(x)->parent = y;
                  RECK2_CHECK(t, !store.add_script(e.m, x) && !store.add_script(e.m, y));
                  e.m.behavior_mut(x)->parent = x;
                  RECK2_CHECK(t, !store.add_script(e.m, x));
              });

    return suite.finish();
}
