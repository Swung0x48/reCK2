// The scheduler on lean code, one case per subsection of docs/notes/ck-scheduling.md
// section 2 (named in each case), plus activation and reset (1.4). The graphs
// are built with the low-level constructors, so children keep the order they
// are added in; toy kernels log the block's name when they run.

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "reck2/interp/interpreter.hpp"
#include "reck2/interp/kernel.hpp"
#include "reck2/lean/cache.hpp"
#include "reck2/lean/store_host.hpp"
#include "reck2/interp/manager.hpp"
#include "reck2/program/edit.hpp"
#include "reck2/program/flags.hpp"
#include "reck2/program/program.hpp"
#include "reck2/program/sort.hpp"
#include "reck2/state/edits.hpp"
#include "reck2/state/mirror.hpp"
#include "reck2/state/store.hpp"
#include "reck2/value/types.hpp"
#include "test.hpp"

using namespace reck2::program;
using namespace reck2::state;
using namespace reck2::interp;
using reck2::value::TypeRegistry;

namespace {

namespace bf = behavior_flags;
using Body = std::function<std::int32_t(BlockContext&)>;

constexpr Guid ToyGuid{0x70790001, 0x00000001};

// Clears input 0, activates output 0: the usual building block.
int pass(BlockContext& c) {
    c.activate_input(0, false);
    c.activate_output(0);
    return block_result::Ok;
}

struct Vm {
    Module m;
    Store store;
    TypeRegistry types;
    KernelRegistry kernels;
    std::optional<Interpreter> interp;
    reck2::lean::Cache cache;
    std::optional<reck2::lean::StoreDriver> lean;
    std::vector<std::string> log;
    PrototypeId toy = m.add_prototype(ToyGuid, 1);
    BehaviorId script;
    std::uint32_t next_host = 1;

    Vm() {
        script = m.add_graph({}, "Script");
        m.behavior_mut(script)->flags |= bf::Script;
        m.add_input(script, "In");
    }

    // A function block with one input and `outs` outputs; its kernel, a host
    // function, logs the name and runs `body`.
    BehaviorId block(BehaviorId graph, const std::string& name, std::int32_t priority, int outs, Body body) {
        const BehaviorId b = m.add_block(graph, toy, name);
        m.behavior_mut(b)->priority = priority;
        m.add_input(b, "In");
        for (int i = 0; i < outs; ++i)
            m.add_output(b, "Out");
        const std::uint32_t host = next_host++;
        m.behavior_mut(b)->function = Kernel{{}, host};
        kernels.add_host(host, [this, name, body](BlockContext& c) {
            log.push_back(name);
            return body(c);
        });
        return b;
    }

    IoId in(BehaviorId b, std::size_t i = 0) const { return m.behavior(b)->inputs[i]; }
    IoId out(BehaviorId b, std::size_t i = 0) const { return m.behavior(b)->outputs[i]; }
    LinkId link(BehaviorId graph, IoId from, IoId to, std::int16_t delay = 0) {
        return m.add_link(graph, from, to, delay);
    }

    // Builds the state block, then activates the script with a reset (input 0
    // goes active), as a scene start does.
    Interpreter& start() {
        store.add_script(m, script);
        make_interpreter().activate(script, true, true);
        return *interp;
    }

    Interpreter& make_interpreter() {
        interp.emplace(m, store, types, kernels);
        lean.emplace(*interp, cache);
        return *interp;
    }

    // One frame of the script: PreProcess, then Execute; the blocks that ran.
    std::string frame() {
        log.clear();
        interp->begin_frame();
        interp->execute(script);
        std::string s;
        for (const std::string& n : log)
            s += (s.empty() ? "" : " ") + n;
        return s;
    }

    std::uint32_t flags(BehaviorId b) const { return store.behavior(b)->flags(); }
    bool active(IoId io) const { return (*store.io(io) & object_flags::IoActive) != 0; }
};

}  // namespace

int main() {
    reck2::test::Suite suite;

    suite.run("2.1 Execute: blocks run through the stack, a popped block runs even if deactivated meanwhile",
              [](reck2::test::Suite& t) {
                  Vm vm;
                  const BehaviorId a = vm.block(vm.script, "A", 0, 2, [](BlockContext& c) {
                      c.activate_output(0);
                      c.activate_output(1);
                      return block_result::Ok;
                  });
                  const BehaviorId b = vm.block(vm.script, "B", 0, 0, [](BlockContext&) { return block_result::Ok; });
                  const BehaviorId c = vm.block(vm.script, "C", 0, 0, [&vm, b](BlockContext&) {
                      vm.interp->activate(b, false, false);  // B is on the stack below C
                      return block_result::Ok;
                  });
                  // A kernel registered by prototype GUID and version.
                  const BehaviorId d = vm.m.add_block(vm.script, vm.toy, "D");
                  vm.m.add_input(d, "In");
                  vm.m.behavior_mut(d)->function = Kernel{vm.toy, 0};
                  vm.kernels.add(ToyGuid, 1, [&vm](BlockContext&) {
                      vm.log.push_back("D");
                      return block_result::Ok;
                  });
                  vm.link(vm.script, vm.in(vm.script), vm.in(a));
                  vm.link(vm.script, vm.out(a, 0), vm.in(b));
                  vm.link(vm.script, vm.out(a, 1), vm.in(c));
                  vm.link(vm.script, vm.out(a, 1), vm.in(d));
                  vm.start();
                  // A's outputs: out 0 queues B, out 1 queues C then D (D on top).
                  // C deactivates B while B waits on the stack; B still runs.
                  RECK2_CHECK(t, vm.frame() == "A D C B");
                  RECK2_CHECK(t, (vm.flags(b) & bf::Active) == 0);
                  RECK2_CHECK(t, (vm.flags(vm.script) & bf::Active) == 0);  // nothing left
                  RECK2_CHECK(t, (vm.flags(a) & bf::ExecutedLastFrame) != 0);
                  vm.interp->begin_frame();
                  RECK2_CHECK(t, (vm.flags(a) & bf::ExecutedLastFrame) == 0);
                  RECK2_CHECK(t, (vm.flags(vm.script) & bf::ExecutedLastFrame) == 0);
              });

    suite.run("2.2 CheckIOsActivation: all sources off before targets on; the first stack is the children order",
              [](reck2::test::Suite& t) {
                  Vm vm;
                  const BehaviorId b = vm.block(vm.script, "B", 0, 0, pass);
                  const BehaviorId a = vm.block(vm.script, "A", 0, 0, pass);
                  // Two links from the script's input: both fire, since the
                  // source is switched off only after the scan.
                  vm.link(vm.script, vm.in(vm.script), vm.in(a));
                  vm.link(vm.script, vm.in(vm.script), vm.in(b));
                  vm.start();
                  RECK2_CHECK(t, vm.frame() == "B A");  // children are [B, A]
                  RECK2_CHECK(t, !vm.active(vm.in(vm.script)));
              });

    suite.run("2.3 FindNextBehaviorsToExecute: LIFO among equals, priority first, runs twice, graph output",
              [](reck2::test::Suite& t) {
                  Vm vm;
                  // P (10) and H (5) start active; P's out 0 -> A, out 1 -> B (both 0).
                  const BehaviorId p = vm.block(vm.script, "P", 10, 2, [](BlockContext& c) {
                      c.activate_output(0);
                      c.activate_output(1);
                      return block_result::Ok;
                  });
                  const BehaviorId h = vm.block(vm.script, "H", 5, 0, pass);
                  const BehaviorId a = vm.block(vm.script, "A", 0, 0, pass);
                  const BehaviorId b = vm.block(vm.script, "B", 0, 1, pass);
                  // B -> X -> Y -> X: X runs again once it has left the stack.
                  int y_runs = 0;
                  const BehaviorId x = vm.block(vm.script, "X", 0, 1, pass);
                  const BehaviorId y = vm.block(vm.script, "Y", 0, 1, [&y_runs](BlockContext& c) {
                      if (++y_runs == 1)
                          c.activate_output(0);
                      return block_result::Ok;
                  });
                  // A sub-graph S whose inner block U links to S's output; S.out -> T.
                  const BehaviorId s = vm.m.add_graph(vm.script, "S");
                  vm.m.add_input(s, "In");
                  vm.m.add_output(s, "Out");
                  const BehaviorId u = vm.block(s, "U", 0, 1, pass);
                  vm.link(s, vm.in(s), vm.in(u));
                  vm.link(s, vm.out(u), vm.out(s));
                  const BehaviorId tt = vm.block(vm.script, "T", 0, 0, pass);
                  vm.link(vm.script, vm.out(y), vm.in(s));

                  vm.link(vm.script, vm.in(vm.script), vm.in(p));
                  vm.link(vm.script, vm.in(vm.script), vm.in(h));
                  vm.link(vm.script, vm.out(p, 0), vm.in(a));
                  vm.link(vm.script, vm.out(p, 1), vm.in(b));
                  vm.link(vm.script, vm.out(p, 1), vm.in(a));  // A is queued already: not again
                  vm.link(vm.script, vm.out(b), vm.in(x));
                  vm.link(vm.script, vm.out(x), vm.in(y));
                  vm.link(vm.script, vm.out(y), vm.in(x));
                  vm.link(vm.script, vm.out(s), vm.in(tt));
                  vm.start();
                  // H (5) waits below P; A and B (0) go under H, B above A since
                  // it was queued last. Y's output fires its links in list
                  // order, S then X, so X runs first, and again Y; then S runs
                  // U, and S's output reaches T in the same frame.
                  RECK2_CHECK(t, vm.frame() == "P H B X Y X Y U T A");
              });

    suite.run("2.4 loop limit: max + 1 pops, CKBR_INFINITELOOP, the rest stays queued", [](reck2::test::Suite& t) {
        Vm vm;
        const BehaviorId x = vm.block(vm.script, "X", 0, 1, pass);
        const BehaviorId y = vm.block(vm.script, "Y", 0, 1, pass);
        vm.link(vm.script, vm.in(vm.script), vm.in(x));
        vm.link(vm.script, vm.out(x), vm.in(y));
        vm.link(vm.script, vm.out(y), vm.in(x));
        Interpreter& in = vm.start();
        in.set_max_iterations(3);
        in.begin_frame();
        RECK2_CHECK(t, in.execute(vm.script) == block_result::InfiniteLoop);
        RECK2_CHECK(t, vm.log == (std::vector<std::string>{"X", "Y", "X", "Y"}));
        const reck2::state::BehaviorRecord& s = *vm.store.behavior(vm.script);
        RECK2_CHECK(t, s.stack == std::vector<BehaviorId>{x});
        RECK2_CHECK(t, (vm.flags(x) & bf::Reserved0) != 0);
        RECK2_CHECK(t, (vm.flags(vm.script) & bf::Active) != 0);  // CheckBehaviorActivity still ran
        // The mirror's bookkeeping item lists the left-over stack: x is child 0.
        const auto items = mirror(vm.m, vm.store, vm.script);
        if (!RECK2_CHECK(t, items.has_value()))
            return;
        int found = 0;
        for (const Item& item : *items)
            if (item.kind == ItemKind::GraphBookkeeping && item.entry == Ref(vm.script))
                found += item.value == std::vector<std::uint8_t>{0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
        RECK2_CHECK(t, found == 1);
    });

    suite.run("2.5 CheckBehaviorActivity: active children, waiting children, delayed link onto an output",
              [](reck2::test::Suite& t) {
                  Vm vm;
                  int runs = 0;
                  const BehaviorId a = vm.block(vm.script, "A", 0, 1, [&runs](BlockContext& c) {
                      c.activate_output(0);
                      return ++runs < 2 ? block_result::ActivateNextFrame : block_result::Ok;
                  });
                  const BehaviorId b = vm.block(vm.script, "B", 0, 1, pass);
                  vm.link(vm.script, vm.in(vm.script), vm.in(a));
                  // Delay 1 (a fresh countdown is 1 too): fires at the end of the
                  // same Execute, onto B's OUTPUT: B goes active anyway.
                  vm.link(vm.script, vm.out(a), vm.out(b), 1);
                  vm.start();
                  RECK2_CHECK(t, vm.frame() == "A");
                  RECK2_CHECK(t, (vm.flags(b) & bf::Active) != 0);
                  RECK2_CHECK(t, vm.active(vm.out(b)));
                  RECK2_CHECK(t, (vm.flags(vm.script) & bf::Active) != 0);
                  // Frame 2: both are active, so both are pushed, A (child 0) on
                  // top; A runs again and stops.
                  RECK2_CHECK(t, vm.frame() == "A B");
                  RECK2_CHECK(t, (vm.flags(vm.script) & bf::Active) != 0);  // B again by A's link
                  RECK2_CHECK(t, vm.frame() == "B");
                  RECK2_CHECK(t, (vm.flags(vm.script) & bf::Active) == 0);
                  // A waiting child keeps the graph alive.
                  vm.store.modify_flags(b, bf::WaitsForMessage, 0);
                  RECK2_CHECK(t, vm.frame().empty());
                  RECK2_CHECK(t, (vm.flags(vm.script) & bf::Active) != 0);
              });

    suite.run("2.6 delays: per Execute countdown, a trigger in flight is swallowed, a fresh countdown is 1",
              [](reck2::test::Suite& t) {
                  {
                      Vm vm;
                      int runs = 0;
                      const BehaviorId a = vm.block(vm.script, "A", 0, 1, [&runs](BlockContext& c) {
                          c.activate_output(0);
                          return ++runs < 2 ? block_result::ActivateNextFrame : block_result::Ok;
                      });
                      const BehaviorId b = vm.block(vm.script, "B", 0, 0, pass);
                      vm.link(vm.script, vm.in(vm.script), vm.in(a));
                      const LinkId l = vm.link(vm.script, vm.out(a), vm.in(b), 2);
                      vm.start();  // the reset loads the countdown: 2
                      RECK2_CHECK(t, vm.frame() == "A");
                      RECK2_CHECK(t, vm.store.link(l)->down->left == 1);
                      RECK2_CHECK(t, vm.store.link(l)->state().old_flags ==
                                         (link_old_flags::InDelayedList | link_old_flags::TriggeredThisFrame));
                      // A fires the link again in flight: not restarted, not listed twice.
                      RECK2_CHECK(t, vm.frame() == "A");
                      RECK2_CHECK(t, vm.store.link(l)->down->left == 0);
                      RECK2_CHECK(t, vm.store.behavior(vm.script)->delayed.empty());
                      RECK2_CHECK(t, vm.frame() == "B");  // triggered in frame 1: runs in 1 + 2
                  }
                  {
                      Vm vm;
                      const BehaviorId a = vm.block(vm.script, "A", 0, 1, pass);
                      const BehaviorId b = vm.block(vm.script, "B", 0, 0, pass);
                      vm.link(vm.script, vm.in(vm.script), vm.in(a));
                      vm.link(vm.script, vm.out(a), vm.in(b), 3);
                      vm.store.add_script(vm.m, vm.script);
                      vm.make_interpreter();
                      // Started without a reset: the countdown is still 1.
                      vm.store.set_io(vm.in(vm.script), object_flags::IoActive);
                      vm.store.modify_flags(vm.script, bf::Active, 0);
                      RECK2_CHECK(t, vm.frame() == "A");
                      RECK2_CHECK(t, vm.frame() == "B");
                  }
              });

    suite.run("2.7 return value: only bit 0 counts, no function keeps the block active, inputs stay on",
              [](reck2::test::Suite& t) {
                  Vm vm;
                  const BehaviorId r = vm.block(vm.script, "R", 0, 0, [](BlockContext& c) {
                      c.activate_input(0, false);
                      return 0xA001;  // CKBR_GENERICERROR_RETRY: bit 0 set
                  });
                  const BehaviorId k = vm.block(vm.script, "K", 0, 0, [](BlockContext&) {
                      return block_result::Break;  // input 0 left on
                  });
                  const BehaviorId n = vm.block(vm.script, "N", 0, 0, pass);
                  vm.m.behavior_mut(n)->function = Kernel{{}, 999};
                  vm.kernels.add_host(999, KernelFn{});  // an empty function is no function
                  for (BehaviorId b : {r, k, n})
                      vm.link(vm.script, vm.in(vm.script), vm.in(b));
                  Interpreter& in = vm.start();
                  RECK2_CHECK(t, vm.frame() == "R K");
                  RECK2_CHECK(t, (vm.flags(r) & bf::Active) != 0);
                  RECK2_CHECK(t, (vm.flags(k) & bf::Active) == 0);
                  RECK2_CHECK(t, vm.active(vm.in(k)));
                  RECK2_CHECK(t, (vm.flags(n) & bf::Active) != 0);
                  RECK2_CHECK(t, in.execute(n) == block_result::GenericError);
                  RECK2_CHECK(t, (vm.flags(n) & bf::Active) != 0);
                  RECK2_CHECK(t, vm.frame() == "R");
                  RECK2_CHECK(t, (vm.flags(vm.script) & bf::Active) != 0);  // N keeps it alive
              });

    suite.run("2.8 IO state: the active bit, and an output switched on outside its block waits a frame",
              [](reck2::test::Suite& t) {
                  Vm vm;
                  const BehaviorId b = vm.block(vm.script, "B", 0, 1, pass);
                  int runs = 0;
                  const BehaviorId a = vm.block(vm.script, "A", 0, 0, [&vm, &runs, b](BlockContext& c) {
                      c.activate_input(0, false);
                      if (++runs == 1)
                          c.interpreter().store().set_io(vm.out(b), object_flags::IoActive);
                      return runs == 1 ? block_result::ActivateNextFrame : block_result::Ok;
                  });
                  const BehaviorId c = vm.block(vm.script, "C", 0, 0, pass);
                  vm.link(vm.script, vm.in(vm.script), vm.in(a));
                  vm.link(vm.script, vm.out(b), vm.in(c));
                  vm.start();
                  RECK2_CHECK(t, vm.frame() == "A");
                  RECK2_CHECK(t, *vm.store.io(vm.out(b)) == object_flags::IoActive);
                  const auto items = mirror(vm.m, vm.store, vm.script);
                  int found = 0;
                  if (RECK2_CHECK(t, items.has_value()))
                      for (const Item& item : *items)
                          if (item.entry == Ref(vm.out(b)))
                              found += item.value == std::vector<std::uint8_t>{0, 0, 0, 0x40};
                  RECK2_CHECK(t, found == 1);
                  RECK2_CHECK(t, vm.frame() == "A C");
                  RECK2_CHECK(t, (vm.flags(b) & bf::Active) == 0);  // B itself never ran
              });

    suite.run("2.3 / 2.2 outside every walk: a link RemoveSubBehaviorLink left in an IO's list fires, a block "
              "RemoveSubBehavior took out runs when a link reaches it, or only goes active from CheckIOsActivation",
              [](reck2::test::Suite& t) {
                  Vm vm;
                  const BehaviorId a = vm.block(vm.script, "A", 0, 1, pass);
                  const BehaviorId b = vm.block(vm.script, "B", 0, 1, pass);
                  const BehaviorId c = vm.block(vm.script, "C", 0, 1, pass);
                  const BehaviorId d = vm.block(vm.script, "D", 0, 1, pass);
                  vm.link(vm.script, vm.in(vm.script), vm.in(a));
                  const LinkId ab = vm.link(vm.script, vm.out(a), vm.in(b));
                  vm.link(vm.script, vm.out(a), vm.in(d));
                  vm.link(vm.script, vm.in(vm.script), vm.in(c));
                  vm.start();
                  // AB leaves the graph's links but stays in A.out's
                  // (CKBehavior::RemoveSubBehaviorLink); C and D leave the
                  // children, their links stay (CKBehavior::RemoveSubBehavior).
                  const bool edited = reck2::state::remove_sub_behavior_link(vm.m, vm.store, vm.script, ab) == ab &&
                                      reck2::program::remove_sub_behavior(vm.m, vm.script, c) == c &&
                                      reck2::program::remove_sub_behavior(vm.m, vm.script, d) == d;
                  vm.store.sync(vm.m);
                  if (!RECK2_CHECK(t, edited))
                      return;
                  // FindNextBehaviorsToExecute walks A.out's links in order:
                  // B, then D on top of it (2.3, LIFO among equals). Neither
                  // is in a children list. CheckIOsActivation activates C's
                  // input and sets C ACTIVE, but only children are pushed.
                  RECK2_CHECK(t, vm.frame() == "A D B");
                  RECK2_CHECK(t, vm.store.link(ab) &&
                                     (vm.store.link(ab)->state().old_flags & link_old_flags::TriggeredThisFrame) != 0);
                  RECK2_CHECK(t, (vm.flags(c) & bf::Active) != 0 && vm.active(vm.in(c)));
                  RECK2_CHECK(t, (vm.flags(d) & (bf::Active | bf::Reserved0)) == 0);
              });

    suite.run("a block edits its graph while it runs: the rest of the same Execute follows the edited lists",
              [](reck2::test::Suite& t) {
                  Vm vm;
                  const BehaviorId b = vm.block(vm.script, "B", 0, 0, pass);
                  const BehaviorId c = vm.block(vm.script, "C", 0, 0, pass);
                  LinkId ab;
                  const BehaviorId a = vm.block(vm.script, "A", 0, 1, [&](BlockContext& ctx) {
                      // A.out leads to C instead of B, and B is destroyed.
                      reck2::program::set_link_end(vm.m, ab, vm.in(c));
                      reck2::program::remove_sub_behavior(vm.m, vm.script, b);
                      vm.m.free_entry(b);
                      vm.store.sync(vm.m);
                      return pass(ctx);
                  });
                  vm.link(vm.script, vm.in(vm.script), vm.in(a));
                  ab = vm.link(vm.script, vm.out(a), vm.in(b));
                  vm.start();
                  RECK2_CHECK(t, vm.frame() == "A C");
                  RECK2_CHECK(t, (vm.flags(vm.script) & bf::Active) == 0);
              });

    suite.run("2.9 flags: next-frame requests, LAUNCHEDONCE, Activate resets on a zero flag word",
              [](reck2::test::Suite& t) {
                  Vm vm;
                  const BehaviorId a = vm.block(vm.script, "A", 0, 0, pass);
                  vm.link(vm.script, vm.in(vm.script), vm.in(a));
                  vm.store.add_script(vm.m, vm.script);
                  Interpreter& in = vm.make_interpreter();
                  in.request_activation(vm.script, true, true);
                  RECK2_CHECK(t, vm.flags(vm.script) == (bf::ActivateNextFrame | bf::ResetNextFrame));
                  in.apply_next_frame(vm.script);
                  RECK2_CHECK(t, vm.flags(vm.script) == (bf::Active | bf::LaunchedOnce));
                  RECK2_CHECK(t, vm.active(vm.in(vm.script)));
                  RECK2_CHECK(t, vm.frame() == "A");
                  // Deactivation: ACTIVE off, no reset.
                  in.request_activation(vm.script, false, false);
                  RECK2_CHECK(t, vm.flags(vm.script) ==
                                     (bf::DeactivateNextFrame | bf::ExecutedLastFrame | bf::LaunchedOnce));
                  in.apply_next_frame(vm.script);
                  RECK2_CHECK(t, vm.flags(vm.script) == (bf::ExecutedLastFrame | bf::LaunchedOnce));
                  // A behaviour that is not a script ignores the request.
                  in.request_activation(a, true, false);
                  RECK2_CHECK(t, (vm.flags(a) & bf::ActivateNextFrame) == 0);
                  // Activate(TRUE, FALSE) resets when the whole flag word is 0.
                  const BehaviorId g = vm.m.add_graph({}, "G");
                  vm.m.behavior_mut(g)->flags = 0;
                  vm.store.add_script(vm.m, g);
                  in.activate(g, true, false);
                  RECK2_CHECK(t, vm.flags(g) == (bf::Active | bf::LaunchedOnce));
                  // Not 0 any more: no reset, which would clear WAITSFORMESSAGE.
                  vm.store.modify_flags(g, bf::WaitsForMessage, 0);
                  in.activate(g, true, false);
                  RECK2_CHECK(t, vm.flags(g) == (bf::Active | bf::LaunchedOnce | bf::WaitsForMessage));
              });

    suite.run("1.4 Reset: countdowns reloaded, delayed list emptied, children off, script input 0 on",
              [](reck2::test::Suite& t) {
                  Vm vm;
                  const BehaviorId a = vm.block(vm.script, "A", 0, 1, [](BlockContext& c) {
                      c.activate_output(0);
                      return block_result::ActivateNextFrame;
                  });
                  const BehaviorId b = vm.block(vm.script, "B", 0, 0, pass);
                  vm.link(vm.script, vm.in(vm.script), vm.in(a));
                  const LinkId l = vm.link(vm.script, vm.out(a), vm.in(b), 5);
                  Interpreter& in = vm.start();
                  vm.frame();
                  vm.frame();
                  RECK2_CHECK(t, vm.store.link(l)->down->left == 3);
                  in.reset(vm.script);
                  RECK2_CHECK(t, vm.store.link(l)->down->left == 5);
                  RECK2_CHECK(t, vm.store.link(l)->state().old_flags == link_old_flags::TriggeredThisFrame);
                  RECK2_CHECK(t, vm.store.behavior(vm.script)->delayed.empty());
                  RECK2_CHECK(t, (vm.flags(a) & bf::Active) == 0);
                  RECK2_CHECK(t, (vm.flags(vm.script) & bf::Active) != 0);  // its own ACTIVE stays
                  RECK2_CHECK(t, vm.active(vm.in(vm.script)));
                  RECK2_CHECK(t, (vm.flags(a) & bf::LaunchedOnce) != 0);
              });

    suite.run("1.2 next-frame table: bucket order, linear probing, rehash, Clear keeps the size",
              [](reck2::test::Suite& t) {
                  using Entries = std::vector<std::pair<std::uint32_t, std::int32_t>>;
                  NextFrameTable table;
                  table.add(9, 1);   // 9 & 7 = 1
                  table.add(1, 1);   // bucket 1 taken: 2
                  table.add(9, -1);  // the same bucket: the count goes to 0
                  RECK2_CHECK(t, table.entries() == (Entries{{9, 0}, {1, 1}}));
                  for (std::uint32_t id : {3u, 4u, 5u, 6u})  // the sixth key doubles the table to 16 buckets
                      table.add(id, 1);
                  table.clear();
                  table.add(9, 1);
                  table.add(1, 1);
                  RECK2_CHECK(t, table.entries() == (Entries{{1, 1}, {9, 1}}));  // with 8 buckets 9 would come first
              });

    suite.run("1.2 behaviour manager: sort on add, activation pass, loop order, removal of an idle object",
              [](reck2::test::Suite& t) {
                  Vm vm;
                  const BehaviorId a = vm.block(vm.script, "A", 0, 0, pass);
                  vm.link(vm.script, vm.in(vm.script), vm.in(a));
                  const BehaviorId idle = vm.m.add_graph({}, "Idle");
                  vm.m.behavior_mut(idle)->flags |= bf::Script;
                  vm.store.add_script(vm.m, vm.script);
                  vm.store.add_script(vm.m, idle);
                  vm.make_interpreter();
                  BehaviorManager manager(*vm.interp);
                  manager.set_priority(10, 0);  // the script's owner
                  manager.set_scripts(10, {vm.script});
                  manager.set_priority(20, 5);  // the idle script's, of higher priority
                  manager.set_scripts(20, {idle});
                  manager.set_priority(30, 0);  // no scripts, the script owner's priority
                  for (std::uint32_t id : {10u, 20u, 30u})
                      manager.add_object_next_frame(id);
                  vm.interp->request_activation(vm.script, true, true);
                  manager.begin_frame();
                  RECK2_CHECK(t, manager.begin_pass(0.0f) == std::vector<BehaviorId>{vm.script});
                  // Appended 10, 20, 30 (bucket order), then the sort RECK2_SORT names:
                  // XDeterministicQSort's selection sort moves the first of two equals
                  // to the end; a stable sort gives 20, 10, 30.
                  const bool original = reck2::program::sort_option_name() == "original";
                  RECK2_CHECK(t, manager.objects() == (original ? std::vector<std::uint32_t>{20, 30, 10}
                                                                : std::vector<std::uint32_t>{20, 10, 30}));
                  // The loop passes 20 and 30 (nothing active: RemoveObjectNextFrame), runs the script.
                  const std::optional<BehaviorId> first = manager.next_script();
                  RECK2_CHECK(t, first == vm.script);
                  vm.log.clear();
                  vm.interp->execute(*first);
                  RECK2_CHECK(t, vm.log == std::vector<std::string>{"A"} && !manager.next_script());
                  RECK2_CHECK(t, manager.next_frame() ==
                                     (std::vector<std::pair<std::uint32_t, std::int32_t>>{{20, -1}, {30, -1}}));
                  manager.begin_frame();
                  manager.begin_pass(0.0f);
                  RECK2_CHECK(t, manager.objects() == std::vector<std::uint32_t>{10});
              });

    return suite.finish();
}
