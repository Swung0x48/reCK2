// Lean code against the reference interpreter: each case builds the same toy
// program three times, runs it in the reference interpreter in one VM, on lean
// code in another and on lean code in the check mode in the third, and
// compares every frame's return value, the stores and the kernel calls. Then
// the parts by themselves: the compiler, the cache, the driver, notifications;
// and the signature table.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "reck2/interp/interpreter.hpp"
#include "reck2/interp/kernel.hpp"
#include "reck2/interp/manager.hpp"
#include "reck2/lean/cache.hpp"
#include "reck2/lean/code.hpp"
#include "reck2/lean/signature.hpp"
#include "reck2/lean/source.hpp"
#include "reck2/lean/store_host.hpp"
#include "reck2/program/edit.hpp"
#include "reck2/program/flags.hpp"
#include "reck2/program/program.hpp"
#include "reck2/reference/graph_interpreter.hpp"
#include "reck2/state/edits.hpp"
#include "reck2/state/store.hpp"
#include "reck2/value/types.hpp"
#include "test.hpp"

using namespace reck2::program;
using namespace reck2::interp;
using reck2::lean::Counts;
using reck2::state::Store;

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

// One VM: a script with input "In", toy blocks whose kernels log their name.
struct World {
    Module m;
    Store store;
    reck2::value::TypeRegistry types;
    KernelRegistry kernels;
    Interpreter interp{m, store, types, kernels};
    reck2::reference::GraphInterpreter reference{interp};
    reck2::lean::Cache cache;
    std::optional<reck2::lean::StoreDriver> lean;  // the reference interpreter while there is none
    std::vector<std::string> log;
    std::function<void(int frame)> before_frame;
    int runs = 0;  // for kernels that act once
    PrototypeId toy = m.add_prototype(ToyGuid, 1);
    BehaviorId script;
    std::uint32_t next_host = 1;

    World() {
        script = m.add_graph({}, "Script");
        m.behavior_mut(script)->flags |= bf::Script;
        m.add_input(script, "In");
        interp.set_graph_executor(&reference);
    }
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    // A function block with one input and `outs` outputs, its kernel a host
    // function that logs the name and runs `body`.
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
    // A sub-graph with one input and one output.
    BehaviorId graph(BehaviorId parent, const std::string& name) {
        const BehaviorId g = m.add_graph(parent, name);
        m.add_input(g, "In");
        m.add_output(g, "Out");
        return g;
    }
    IoId in(BehaviorId b) const { return m.behavior(b)->inputs[0]; }
    IoId out(BehaviorId b) const { return m.behavior(b)->outputs[0]; }
    LinkId link(BehaviorId graph, IoId from, IoId to, std::int16_t delay = 0) {
        return m.add_link(graph, from, to, delay);
    }

    // Starts the script as a scene start does: activated with a reset.
    void start() {
        store.add_script(m, script);
        interp.activate(script, true, true);
    }

    // One frame: PreProcess, then the script's Execute.
    std::int32_t frame(int f) {
        if (before_frame) {
            before_frame(f);  // may edit the program
            store.sync(m);
        }
        interp.begin_frame();
        return interp.execute(script);
    }
};

using Build = std::function<void(World&)>;

// Gives the lean run's counts.
Counts compare(reck2::test::Suite& t, const Build& build, int frames) {
    World reference;
    World lean;
    World checked;
    for (World* w : {&reference, &lean, &checked}) {
        build(*w);
        if (w != &reference)
            w->lean.emplace(w->interp, w->cache);
        w->start();
    }
    checked.lean->set_check(true);
    for (int f = 0; f < frames; ++f) {
        const std::int32_t ret = reference.frame(f);
        RECK2_CHECK(t, ret == lean.frame(f) && ret == checked.frame(f));
        RECK2_CHECK(t, reference.store == lean.store && reference.store == checked.store);
    }
    RECK2_CHECK(t, reference.log == lean.log && reference.log == checked.log && !lean.log.empty());
    RECK2_CHECK(t, reference.reference.executes() == lean.lean->executes() && lean.reference.executes() == 0);
    RECK2_CHECK(t, checked.lean->counts().disagreements == 0);
    return lean.lean->counts();
}

// The script's graph as the compiler gets it.
reck2::lean::Source source(World& w, reck2::lean::Options options = {}) {
    w.store.sync(w.m);
    return reck2::lean::read(w.m, *w.store.behavior(w.script), {}, options).source;
}

}  // namespace

int main() {
    reck2::test::Suite suite;

    suite.run("2.3 an output fires its links in its own list's order, not the graph's; LIFO among equals, "
              "priority first",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId a = w.block(w.script, "A", 0, 1, pass);
                          // B and C (priority 3) stack LIFO; D (5) goes above them.
                          const BehaviorId b = w.block(w.script, "B", 3, 0, pass);
                          const BehaviorId cc = w.block(w.script, "C", 3, 0, pass);
                          const BehaviorId d = w.block(w.script, "D", 5, 0, pass);
                          w.link(w.script, w.in(w.script), w.in(a));
                          const LinkId ab = w.link(w.script, w.out(a), w.in(b));
                          const LinkId ac = w.link(w.script, w.out(a), w.in(cc));
                          w.link(w.script, w.out(a), w.in(d));
                          // The graph lists A->C before A->B; A.out lists A->B first.
                          std::vector<LinkId>& links = w.m.behavior_mut(w.script)->links;
                          std::iter_swap(std::find(links.begin(), links.end(), ab),
                                         std::find(links.begin(), links.end(), ac));
                      },
                      1);
                  RECK2_CHECK(t, c.on_the_spot == 1 && c.stops == 0);
              });

    suite.run("2.3 a block runs twice in one frame; a link onto the graph's own input queues nothing",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId x = w.block(w.script, "X", 0, 1, pass);
                          const BehaviorId y = w.block(w.script, "Y", 0, 1, [&w](BlockContext& ctx) {
                              ctx.activate_input(0, false);
                              if (++w.runs == 1)
                                  ctx.activate_output(0);
                              return block_result::Ok;
                          });
                          w.link(w.script, w.in(w.script), w.in(x));
                          w.link(w.script, w.out(x), w.in(y));
                          w.link(w.script, w.out(y), w.in(x));
                          w.link(w.script, w.out(y), w.in(w.script));
                      },
                      1);
                  RECK2_CHECK(t, c.stops == 0);
              });

    suite.run("2.4 loop limit: the break, CKBR_INFINITELOOP, the left-over stack and RESERVED0 into the next frames",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId x = w.block(w.script, "X", 0, 1, pass);
                          const BehaviorId y = w.block(w.script, "Y", 0, 1, pass);
                          w.link(w.script, w.in(w.script), w.in(x));
                          w.link(w.script, w.out(x), w.in(y));
                          w.link(w.script, w.out(y), w.in(x));
                          w.interp.set_max_iterations(3);
                      },
                      3);
                  RECK2_CHECK(t, c.stops == 0);
              });

    suite.run("2.6 delays: a countdown of 3 in flight across frames, a trigger in flight is swallowed; 2.5 a "
              "child waiting for a message keeps the graph active",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId a = w.block(w.script, "A", 0, 1, [&w](BlockContext& ctx) {
                              ctx.activate_output(0);
                              return ++w.runs < 3 ? block_result::ActivateNextFrame : block_result::Ok;
                          });
                          const BehaviorId b = w.block(w.script, "B", 0, 0, pass);
                          w.link(w.script, w.in(w.script), w.in(a));
                          w.link(w.script, w.out(a), w.in(b), 3);
                          // B ran in frame 3; from frame 4 only its bit keeps the graph ACTIVE.
                          w.before_frame = [&w, b](int f) {
                              if (f == 4)
                                  w.store.behavior(b)->flags |= bf::WaitsForMessage;
                          };
                      },
                      6);
                  RECK2_CHECK(t, c.stops == 0);
              });

    suite.run("2.5 a delayed link onto the graph's own output: the graph goes active, its parent sees the output "
              "in the same frame",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId s = w.graph(w.script, "S");
                          const BehaviorId u = w.block(s, "U", 0, 1, pass);
                          w.link(s, w.in(s), w.in(u));
                          w.link(s, w.out(u), w.out(s), 1);
                          const BehaviorId tt = w.block(w.script, "T", 0, 0, pass);
                          w.link(w.script, w.in(w.script), w.in(s));
                          w.link(w.script, w.out(s), w.in(tt));
                      },
                      2);
                  RECK2_CHECK(t, c.stops == 0);
              });

    suite.run("2.7 a block without a function keeps itself and its graph active", [](reck2::test::Suite& t) {
        const Counts c = compare(
            t,
            [](World& w) {
                const BehaviorId a = w.block(w.script, "A", 0, 0, pass);
                const BehaviorId n = w.block(w.script, "N", 0, 0, pass);
                w.m.behavior_mut(n)->function = Kernel{{}, 999};  // nothing registered
                w.link(w.script, w.in(w.script), w.in(a));
                w.link(w.script, w.in(w.script), w.in(n));
            },
            2);
        RECK2_CHECK(t, c.stops == 0);
    });

    suite.run("2.1 a kernel executes its own graph again: the inner Execute rebuilds the shared stack",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId a = w.block(w.script, "A", 0, 1, [&w](BlockContext& ctx) {
                              if (++w.runs == 1)
                                  ctx.interpreter().execute(w.script);
                              return pass(ctx);
                          });
                          const BehaviorId b = w.block(w.script, "B", 0, 1, pass);
                          const BehaviorId cc = w.block(w.script, "C", 0, 0, pass);
                          w.link(w.script, w.in(w.script), w.in(a));
                          w.link(w.script, w.in(w.script), w.in(b));
                          w.link(w.script, w.out(a), w.in(b));
                          w.link(w.script, w.out(b), w.in(cc));
                      },
                      1);
                  RECK2_CHECK(t, c.stops == 0);
              });

    suite.run("a kernel edits its own graph: the Execute goes on in new code at the same place",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          // K delays its output's first link, to B, so B must not run
                          // now, which the code made before the edit would not know.
                          // C and D then ping-pong into the loop limit, reached in
                          // time only if K's pop is still counted.
                          const BehaviorId b = w.block(w.script, "B", 0, 0, pass);
                          const BehaviorId cc = w.block(w.script, "C", 0, 1, pass);
                          const BehaviorId d = w.block(w.script, "D", 0, 1, pass);
                          const BehaviorId k = w.block(w.script, "K", 0, 1, [&w](BlockContext& ctx) {
                              if (++w.runs == 1) {
                                  set_link_delay(w.m, w.m.io(ctx.output(0))->links[0], 2);
                                  w.store.sync(w.m);
                              }
                              return pass(ctx);
                          });
                          w.link(w.script, w.in(w.script), w.in(k));
                          w.link(w.script, w.out(k), w.in(b));
                          w.link(w.script, w.out(k), w.in(cc));
                          w.link(w.script, w.out(cc), w.in(d));
                          w.link(w.script, w.out(d), w.in(cc));
                          w.interp.set_max_iterations(3);
                      },
                      2);
                  RECK2_CHECK(t, c.stops == 1 && c.taken_out == 1 && c.on_the_spot == 1);
              });

    suite.run("a kernel edits a sibling sub-graph and executes it: new code runs that sub-graph, then the "
              "parent goes on",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId s = w.graph(w.script, "S");
                          const BehaviorId u = w.block(s, "U", 0, 0, pass);
                          const LinkId su = w.link(s, w.in(s), w.in(u));
                          // K delays S's inner link, then runs S with its input on:
                          // U must not run now.
                          const BehaviorId k = w.block(w.script, "K", 0, 0, [&w, s, su](BlockContext& ctx) {
                              if (++w.runs == 1) {
                                  set_link_delay(w.m, su, 2);
                                  w.store.sync(w.m);
                                  *ctx.interpreter().store().io(w.in(s)) |= object_flags::IoActive;
                                  ctx.interpreter().execute(s);
                              }
                              return pass(ctx);
                          });
                          w.link(w.script, w.in(w.script), w.in(k));
                      },
                      3);
                  RECK2_CHECK(t, c.on_the_spot == 2 && c.stops == 1);
              });

    // As CK2 does with an access violation: the kernel around it catches it.
    suite.run("an Execute inside a kernel breaks off and the kernel goes on: so does the graph around it",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId s = w.graph(w.script, "S");
                          const BehaviorId u = w.block(s, "U", 0, 0, [](BlockContext&) -> std::int32_t { throw 0; });
                          w.link(s, w.in(s), w.in(u));
                          const BehaviorId k = w.block(w.script, "K", 0, 1, [&w, s](BlockContext& ctx) {
                              *ctx.interpreter().store().io(w.in(s)) |= object_flags::IoActive;
                              try {
                                  ctx.interpreter().execute(s);
                              } catch (int) {
                              }
                              return pass(ctx);
                          });
                          const BehaviorId b = w.block(w.script, "B", 0, 0, pass);
                          w.link(w.script, w.in(w.script), w.in(k));
                          w.link(w.script, w.out(k), w.in(b));
                      },
                      1);
                  RECK2_CHECK(t, c.stops == 0);
              });

    suite.run("a block RemoveSubBehavior took out is still a link's end: it runs, and the graph's code follows its "
              "priority",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId a = w.block(w.script, "A", 0, 1, [](BlockContext& ctx) {
                              ctx.activate_output(0);
                              return block_result::ActivateNextFrame;
                          });
                          const BehaviorId x = w.block(w.script, "X", 0, 0, pass);
                          const BehaviorId y = w.block(w.script, "Y", 5, 0, pass);
                          w.link(w.script, w.in(w.script), w.in(a));
                          w.link(w.script, w.out(a), w.in(y));
                          w.link(w.script, w.out(a), w.in(x));
                          remove_sub_behavior(w.m, w.script, x);
                          // X is a root of its own now; it goes above Y, which code
                          // keeping X's old priority would not do.
                          w.before_frame = [&w, x](int f) {
                              if (f == 1)
                                  set_priority(w.m, x, 10);
                          };
                      },
                      2);
                  RECK2_CHECK(t, c.on_the_spot == 2 && c.taken_out == 1 && c.stops == 0);
              });

    suite.run("a link RemoveSubBehaviorLink left in its start's list still fires", [](reck2::test::Suite& t) {
        const Counts c = compare(
            t,
            [](World& w) {
                const BehaviorId a = w.block(w.script, "A", 0, 1, pass);
                const BehaviorId b = w.block(w.script, "B", 0, 0, pass);
                w.link(w.script, w.in(w.script), w.in(a));
                const LinkId ab = w.link(w.script, w.out(a), w.in(b));
                reck2::state::remove_sub_behavior_link(w.m, w.store, w.script, ab);
            },
            1);
        RECK2_CHECK(t, c.stops == 0);
    });

    suite.run("a link of the parent graph ends inside a sub-graph: the parent queues and runs the inner block",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId s = w.graph(w.script, "S");
                          const BehaviorId u = w.block(s, "U", 0, 0, pass);
                          const BehaviorId a = w.block(w.script, "A", 0, 1, pass);
                          w.link(w.script, w.in(w.script), w.in(a));
                          w.link(w.script, w.out(a), w.in(u));
                      },
                      1);
                  RECK2_CHECK(t, c.stops == 0);
              });

    suite.run("a block in two children lists of one root (AddSubBehavior leaves the old list) runs from both",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId g1 = w.graph(w.script, "G1");
                          const BehaviorId g2 = w.graph(w.script, "G2");
                          const BehaviorId x = w.block(g1, "X", 0, 0, pass);
                          add_sub_behavior(w.m, g2, x);
                          w.link(w.script, w.in(w.script), w.in(g1));
                          w.link(w.script, w.in(w.script), w.in(g2));
                          w.link(g1, w.in(g1), w.in(x));
                          w.link(g2, w.in(g2), w.in(x));
                      },
                      1);
                  RECK2_CHECK(t, c.stops == 0);
              });

    suite.run("a kernel put a behaviour of another script on the stack: the driver makes code that has it",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId other = w.m.add_graph({}, "Other");
                          const BehaviorId z = w.block(other, "Z", 0, 0, pass);
                          const BehaviorId a = w.block(w.script, "A", 0, 0, [&w, z](BlockContext& ctx) {
                              ctx.interpreter().store().behavior(w.script)->stack.push_back(z);
                              return pass(ctx);
                          });
                          w.link(w.script, w.in(w.script), w.in(a));
                      },
                      1);
                  RECK2_CHECK(t, c.stops == 1 && c.taken_out == 0);
              });

    suite.run("a kernel destroys a block that is on the stack, and a new block takes its record: the Execute goes on "
              "without either",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          // A fires every frame and queues B, then K above it.
                          // In frame 2 K destroys B, queued below it, and adds N.
                          const BehaviorId a = w.block(w.script, "A", 0, 1, [](BlockContext& ctx) {
                              ctx.activate_input(0, false);
                              ctx.activate_output(0);
                              return block_result::ActivateNextFrame;
                          });
                          const BehaviorId b = w.block(w.script, "B", 0, 0, pass);
                          const BehaviorId k = w.block(w.script, "K", 0, 0, [&w, b](BlockContext& ctx) {
                              if (++w.runs == 3) {
                                  const Ref gone[] = {b, w.in(b)};
                                  destroy(w.m, gone, true);
                                  w.store.sync(w.m);
                                  w.block(w.script, "N", 0, 0, pass);
                                  w.store.sync(w.m);
                              }
                              return pass(ctx);
                          });
                          w.link(w.script, w.in(w.script), w.in(a));
                          w.link(w.script, w.out(a), w.in(b));
                          w.link(w.script, w.out(a), w.in(k));
                      },
                      5);
                  // On the way, B's place on the stack is popped and counted.
                  RECK2_CHECK(t, c.stops == 2 && c.taken_out >= 1);
              });

    suite.run("a kernel destroys the sub-graph it runs in, and later the script itself: each Execute ends there",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const auto kill = [&w](BehaviorId g) {
                              const Ref gone[] = {g};
                              destroy(w.m, gone, true);
                              w.store.sync(w.m);
                          };
                          const BehaviorId s = w.graph(w.script, "S");
                          const BehaviorId k = w.block(s, "K", 0, 0, [kill, s](BlockContext&) {
                              kill(s);
                              return block_result::Ok;
                          });
                          const BehaviorId a = w.block(w.script, "A", 0, 0, [&w, kill](BlockContext&) {
                              if (++w.runs == 2)
                                  kill(w.script);
                              return block_result::ActivateNextFrame;
                          });
                          w.link(w.script, w.in(w.script), w.in(s));
                          w.link(w.script, w.in(w.script), w.in(a));
                          w.link(s, w.in(s), w.in(k));
                      },
                      3);
                  RECK2_CHECK(t, c.stops == 3);
              });

    suite.run("a sub-graph's link from its output to its input is in the output's list, which the parent walks too",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          // U fires G's output every other run: G runs twice
                          // in a frame, and the second scan clears the bit
                          // the parent set after the first.
                          const BehaviorId g = w.graph(w.script, "G");
                          const BehaviorId u = w.block(g, "U", 0, 1, [&w](BlockContext& ctx) {
                              ctx.activate_input(0, false);
                              if (++w.runs % 2 != 0)
                                  ctx.activate_output(0);
                              return block_result::Ok;
                          });
                          w.link(g, w.in(g), w.in(u));
                          w.link(g, w.out(u), w.out(g));
                          w.link(g, w.out(g), w.in(g));
                          w.link(w.script, w.in(w.script), w.in(g));
                          w.before_frame = [&w](int) { *w.store.io(w.in(w.script)) |= object_flags::IoActive; };
                      },
                      4);
                  RECK2_CHECK(t, c.stops == 0);
              });

    suite.run("a delayed link moved from a sub-graph to its parent while it counts down is still in the sub-graph's "
              "delayed list",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          // U polls and fires once. In frame 2 its link goes
                          // to the script, from X to Y; S's delayed walk
                          // still counts it down and starts Y in frame 5.
                          const BehaviorId s = w.graph(w.script, "S");
                          const BehaviorId u = w.block(s, "U", 0, 1, [&w](BlockContext& ctx) {
                              ctx.activate_input(0, false);
                              if (++w.runs == 1)
                                  ctx.activate_output(0);
                              return block_result::ActivateNextFrame;
                          });
                          const BehaviorId x = w.block(w.script, "X", 0, 1, pass);
                          const BehaviorId y = w.block(w.script, "Y", 0, 0, pass);
                          w.link(s, w.in(s), w.in(u));
                          const LinkId l = w.link(s, w.out(u), w.out(s), 6);
                          w.link(w.script, w.in(w.script), w.in(s));
                          w.before_frame = [&w, s, l, x, y](int f) {
                              if (f != 2)
                                  return;
                              remove_sub_behavior_link(w.m, s, l);
                              set_link_start(w.m, l, w.out(x));
                              set_link_end(w.m, l, w.in(y));
                              add_sub_behavior_link(w.m, w.script, l);
                          };
                      },
                      8);
                  RECK2_CHECK(t, c.on_the_spot == 2 && c.stops == 0);
              });

    suite.run("a kernel in a sub-graph edits the script above it: the sub-graph and then the script go on in new "
              "code; a block taken out of the script while it is on the stack still runs",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId s = w.graph(w.script, "S");
                          const BehaviorId a = w.block(w.script, "A", 0, 1, pass);
                          const BehaviorId queued = w.block(w.script, "Queued", -1, 1, pass);
                          const BehaviorId after = w.block(w.script, "After", 0, 0, pass);
                          const LinkId to_after = w.link(w.script, w.out(s), w.in(after));
                          const BehaviorId k = w.block(s, "K", 0, 1, [&w, s, queued, to_after](BlockContext& ctx) {
                              if (++w.runs == 1) {
                                  remove_sub_behavior(w.m, w.script, queued);
                                  set_link_delay(w.m, to_after, 1);
                                  set_priority(w.m, s, 1);
                                  w.store.sync(w.m);
                                  w.interp.activate(w.script, true, false);  // an activation after it changes nothing
                              }
                              return pass(ctx);
                          });
                          w.link(s, w.in(s), w.in(k));
                          w.link(s, w.out(k), w.out(s));
                          w.link(w.script, w.in(w.script), w.in(a));
                          w.link(w.script, w.out(a), w.in(queued));
                          w.link(w.script, w.out(a), w.in(s));
                      },
                      3);
                  RECK2_CHECK(t, c.stops == 2 && c.taken_out == 1);
              });

    suite.run("the loop limit is the one the Execute began with", [](reck2::test::Suite& t) {
        compare(
            t,
            [](World& w) {
                const BehaviorId x = w.block(w.script, "X", 0, 1, [&w](BlockContext& ctx) {
                    ctx.interpreter().set_max_iterations(++w.runs + 1);
                    return pass(ctx);
                });
                w.link(w.script, w.in(w.script), w.in(x));
                w.link(w.script, w.out(x), w.in(x));
                w.interp.set_max_iterations(5);
            },
            3);
    });

    // A fires B and then C, which its output lists in that order.
    const auto small = [](World& w) {
        const BehaviorId a = w.block(w.script, "A", 0, 1, pass);
        const BehaviorId b = w.block(w.script, "B", 0, 0, pass);
        const BehaviorId cc = w.block(w.script, "C", 0, 0, pass);
        w.link(w.script, w.in(w.script), w.in(a));
        w.link(w.script, w.out(a), w.in(b));
        w.link(w.script, w.out(a), w.in(cc));
        return a;
    };

    suite.run("the same input compiles to the same code, without an instance; two scripts share it and keep their "
              "own state",
              [&small](reck2::test::Suite& t) {
                  World w;
                  small(w);
                  const reck2::lean::Source from = source(w);
                  const reck2::lean::Code code = reck2::lean::compile(from);
                  RECK2_CHECK(t, code == reck2::lean::compile(from) && !code.code.empty());

                  World other;  // its entries have other numbers
                  other.block(other.script, "Gone", 0, 0, pass);
                  const Ref gone[] = {other.m.behavior(other.script)->children[0]};
                  destroy(other.m, gone, true);
                  other.next_host = 1;
                  small(other);
                  RECK2_CHECK(t, source(other) == from);
                  reck2::lean::Cache cache;
                  for (World* x : {&w, &other}) {
                      x->lean.emplace(x->interp, cache);
                      x->start();
                  }
                  w.frame(0);
                  RECK2_CHECK(t, cache.compiles() == 1 && w.log == std::vector<std::string>({"A", "C", "B"}));
                  RECK2_CHECK(t, other.log.empty() && (other.store.behavior(other.script)->flags & bf::Active) != 0);
                  other.frame(0);
                  RECK2_CHECK(t, cache.compiles() == 1 && cache.hits() == 1 && other.log == w.log);
                  w.lean.reset();  // before the cache
                  other.lean.reset();
              });

    suite.run("a kept code is found by the whole key: each input changed alone compiles anew, changed back it is found",
              [&small](reck2::test::Suite& t) {
                  World w;
                  const BehaviorId a = small(w);
                  reck2::lean::Cache cache;
                  cache.get(source(w));
                  const auto missed_once = [&](const auto& change, const auto& back) {
                      const std::uint64_t before = cache.compiles();
                      change();
                      cache.get(source(w));
                      const bool missed = cache.compiles() == before + 1;
                      back();
                      cache.get(source(w));
                      return missed && cache.compiles() == before + 1;
                  };
                  const LinkId ab = w.m.io(w.out(a))->links[0];
                  RECK2_CHECK(t, missed_once([&] { set_link_delay(w.m, ab, 1); }, [&] { set_link_delay(w.m, ab, 0); }));
                  const Kernel own = w.m.behavior(a)->function;
                  RECK2_CHECK(t, missed_once([&] { w.m.behavior_mut(a)->function = Kernel{w.toy, 0}; },
                                             [&] { w.m.behavior_mut(a)->function = own; }));
                  const auto swap_links = [&] { std::swap(w.m.io_mut(w.out(a))->links[0], w.m.io_mut(w.out(a))->links[1]); };
                  RECK2_CHECK(t, missed_once(swap_links, swap_links));
                  const std::uint64_t before = cache.compiles();
                  cache.get(source(w, {.generic_only = true}));
                  cache.get(source(w, {.blocks = 1}));
                  cache.get(source(w, {.blocks = 2}));
                  RECK2_CHECK(t, cache.compiles() == before + 3);
              });

    suite.run("prepared scripts run without a compilation; an edit between two frames makes one", [&small](reck2::test::Suite& t) {
        World w;
        const BehaviorId a = small(w);
        w.lean.emplace(w.interp, w.cache);
        w.start();
        BehaviorManager manager(w.interp);
        manager.begin_pass(0.0f);
        RECK2_CHECK(t, w.cache.compiles() == 1 && w.lean->counts().batch == 1);
        for (int f = 0; f < 5; ++f)
            w.frame(f);
        const Counts& c = w.lean->counts();
        RECK2_CHECK(t, c.executes == 5 && c.on_the_spot == 0 && c.stops == 0 && w.cache.compiles() == 1);
        // Two notices, the second of something the script does not use, which
        // does not bring its code back.
        set_priority(w.m, a, 7);
        w.store.sync(w.m);
        w.m.add_graph({}, "Far");
        w.store.sync(w.m);
        w.frame(5);
        RECK2_CHECK(t, c.taken_out == 1 && c.on_the_spot == 1 && w.cache.compiles() == 2);
        // The next one is made before the pass.
        set_priority(w.m, a, 8);
        w.store.sync(w.m);
        manager.begin_pass(0.0f);
        w.frame(6);
        RECK2_CHECK(t, c.batch == 2 && c.on_the_spot == 1 && w.cache.compiles() == 3);
    });

    suite.run("every program fact in the records, changed alone, takes the code out", [&small](reck2::test::Suite& t) {
        const auto swapped = [](auto& list) { std::swap(list.at(0), list.at(1)); };
        // Each keeps the others as they are; A is the script's child 0.
        const std::pair<const char*, std::function<void(World&, BehaviorId a)>> edits[] = {
            {"how it runs", [](World& w, BehaviorId) { w.m.behavior_mut(w.script)->flags |= bf::UseFunction; }},
            {"priority", [](World& w, BehaviorId a) { w.m.behavior_mut(a)->priority = 7; }},
            {"function", [](World& w, BehaviorId a) { w.m.behavior_mut(a)->function = Kernel{w.toy, 0}; }},
            {"outputs", [&](World& w, BehaviorId a) { swapped(w.m.behavior_mut(a)->outputs); }},
            {"a graph's links", [&](World& w, BehaviorId) { swapped(w.m.behavior_mut(w.script)->links); }},
            {"children", [&](World& w, BehaviorId) { swapped(w.m.behavior_mut(w.script)->children); }},
            {"IO direction", [](World& w, BehaviorId a) { w.m.io_mut(w.in(a))->object_flags ^= object_flags::IoTypeMask; }},
            {"IO owner", [](World& w, BehaviorId a) { w.m.io_mut(w.in(a))->owner = w.script; }},
            {"an IO's links", [&](World& w, BehaviorId a) { swapped(w.m.io_mut(w.out(a))->links); }},
            {"delay", [](World& w, BehaviorId a) { w.m.link_mut(w.m.io(w.out(a))->links[0])->initial_delay = 1; }},
            {"start", [](World& w, BehaviorId a) { w.m.link_mut(w.m.io(w.out(a))->links[0])->start = w.m.behavior(a)->outputs[1]; }},
            {"end", [](World& w, BehaviorId a) { w.m.link_mut(w.m.io(w.out(a))->links[0])->end = w.in(a); }},
        };
        for (const auto& [name, edit] : edits) {
            World w;
            const BehaviorId a = small(w);
            w.m.add_output(a, "Second");
            w.lean.emplace(w.interp, w.cache);
            w.lean->set_check(true);
            w.start();
            w.interp.prepare();
            edit(w, a);
            w.store.sync(w.m);
            const bool told = w.lean->counts().taken_out == 1;
            w.frame(0);
            if (!RECK2_CHECK(t, told && w.lean->counts().disagreements == 0))
                std::printf("  %s: told %d, disagreements %d\n", name, told,
                            static_cast<int>(w.lean->counts().disagreements));
        }
    });

    suite.run("an optimised entry that leaves goes on in the generic code of the same place", [&small](reck2::test::Suite& t) {
        using namespace reck2::lean;
        World reference;
        World w;
        small(reference);
        small(w);
        for (World* x : {&reference, &w})
            x->start();
        // An entry for "the script's input is on, nothing is active", which
        // leaves with A on the stack, in place of the scan.
        StoreReading r = read(w.m, *w.store.behavior(w.script), {}, {});
        Compiled made{std::move(r.source), {}};
        made.code = compile(made.source);
        const Source::Behavior& script = made.source.behaviors[0];
        const Source::Link& in = made.source.links[script.links[0]];
        const std::uint32_t a = script.children[0];
        Procedure& p = made.code.procedures[0];
        p.entry = static_cast<std::uint32_t>(made.code.code.size());
        for (const Instr& i : {Instr{Op::LinkSet, 0, script.links[0], link_old_flags::TriggeredThisFrame},
                               Instr{Op::IoClear, 0, in.start, 0}, Instr{Op::IoSet, 0, in.end, 0},
                               Instr{Op::FlagSet, 0, a, bf::Active | bf::Reserved0}, Instr{Op::StackClear, 0, 0, 0},
                               Instr{Op::Push, 0, a, 0}, Instr{Op::Branch, 0, p.loop, 0}})
            made.code.code.push_back(i);
        struct OneInstance final : GraphExecutor {
            StoreHost host;
            Executor<StoreHost> executor{host};
            Instance<StoreHost> instance;
            OneInstance(Interpreter& interp, std::shared_ptr<const Compiled> code, Records<StoreHost> records)
                : host(interp), instance(link(host, std::move(code), std::move(records))) {}
            std::int32_t execute_graph(reck2::state::BehaviorRecord& graph) override {
                executor.start(instance, graph);
                return executor.run(0) ? executor.result() : block_result::GenericError;
            }
        } optimised(w.interp, std::make_shared<const Compiled>(std::move(made)), std::move(r.records));
        w.interp.set_graph_executor(&optimised);
        RECK2_CHECK(t, reference.frame(0) == w.frame(0));
        RECK2_CHECK(t, w.log == reference.log && w.log.size() == 3 && w.store == reference.store);
    });

    suite.run("the check mode reports a change nobody notified", [&small](reck2::test::Suite& t) {
        World w;
        const BehaviorId a = small(w);
        w.lean.emplace(w.interp, w.cache);
        w.lean->set_check(true);
        w.start();
        w.frame(0);
        RECK2_CHECK(t, w.lean->counts().disagreements == 0);
        // Not synced: the store is behind the module.
        set_priority(w.m, a, 7);
        w.interp.activate(w.script, true, true);
        w.frame(1);
        RECK2_CHECK(t, w.lean->counts().disagreements == 1);
        // Synced, but the store has nobody to tell.
        w.store.set_listener(nullptr);
        set_priority(w.m, a, 8);
        w.store.sync(w.m);
        w.interp.activate(w.script, true, true);
        w.frame(2);
        RECK2_CHECK(t, w.lean->counts().disagreements > 1);
    });

    // The signature table and the reach of a local call (lean-code.md section
    // 11), which the replay's check uses.
    suite.run("a local call reaches the block's own part, the operations its inputs read and the destinations of "
              "what it writes; a row covers its prototype's own function at its version only",
              [](reck2::test::Suite& t) {
                  World w;
                  constexpr Guid Int{0x5a5a0001, 0x00000001};
                  const PrototypeId test = w.m.add_prototype({0x17d66d26, 0x726b7dec}, 0x00010000);  // "Test"
                  const BehaviorId b = w.m.add_block(w.script, test, "T");
                  w.m.add_input(b, "In");
                  w.m.add_output(b, "Out");
                  const ParamInId in = w.m.add_input_param(b, Int, "A");
                  const ParamId out = w.m.add_output_param(b, Int, "R");
                  const ParamId dest = w.m.add_local_param(w.script, Int, "Dest");
                  const ParamId far = w.m.add_local_param(w.script, Int, "Far");
                  w.m.add_destination_raw(out, dest);
                  // A reads op1's output, whose first input reads op2's; op2 reads Far.
                  const Operation op1 = *w.m.operation(w.m.add_operation(w.script, {1, 1}, Int, Int, Int));
                  const Operation op2 = *w.m.operation(w.m.add_operation(w.script, {1, 1}, Int, Int, Int));
                  w.m.set_source_raw(in, op1.out);
                  w.m.set_source_raw(op1.in1, op2.out);
                  w.m.set_source_raw(op2.in1, far);
                  const BehaviorId c = w.block(w.script, "C", 0, 1, pass);

                  const reck2::lean::Reach r = reck2::lean::reach(w.m, w.interp.values(), b);
                  const auto has = [&r](Ref e) { return std::find(r.entries.begin(), r.entries.end(), e) != r.entries.end(); };
                  RECK2_CHECK(t, has(w.in(b)) && has(w.out(b)) && has(in) && has(out) && has(dest));
                  RECK2_CHECK(t, has(op1.out) && has(op2.out) && r.entries.size() == 7);
                  RECK2_CHECK(t, !has(op1.in1) && !has(far) && !has(w.in(c)));
                  using reck2::state::ItemKind;
                  RECK2_CHECK(t, reck2::lean::may_change(r, {ItemKind::BehaviorFlags, b, b}, bf::Active | bf::WaitsForMessage));
                  RECK2_CHECK(t, !reck2::lean::may_change(r, {ItemKind::BehaviorFlags, b, b}, bf::Reserved0));
                  RECK2_CHECK(t, !reck2::lean::may_change(r, {ItemKind::BehaviorFlags, c, c}, 0));
                  RECK2_CHECK(t, !reck2::lean::may_change(r, {ItemKind::InputIo, w.in(c), c}, 0));

                  RECK2_CHECK(t, reck2::lean::signature_of(w.m, b) == nullptr);  // no function
                  w.m.behavior_mut(b)->function = Kernel{test, 0};
                  const reck2::lean::Signature* row = reck2::lean::signature_of(w.m, b);
                  RECK2_CHECK(t, row && std::string(row->name) == "Test");
                  w.m.behavior_mut(b)->function = Kernel{{}, 7};  // a host function
                  RECK2_CHECK(t, reck2::lean::signature_of(w.m, b) == nullptr);
                  w.m.behavior_mut(b)->function = Kernel{test, 0};
                  w.m.behavior_mut(b)->prototype = w.m.add_prototype({0x17d66d26, 0x726b7dec}, 0x00020000);
                  RECK2_CHECK(t, reck2::lean::signature_of(w.m, b) == nullptr);
              });

    // The read side of the signatures: a call reaching an operation of the
    // operation table is opaque, whatever its row; so is an Op whose operation
    // cannot be told, and a call that reads through another root's entries.
    suite.run("a call that reaches an operation reading script state is opaque; an Op runs the operation its GUID "
              "locals name",
              [](reck2::test::Suite& t) {
                  World w;
                  constexpr Guid Int{0x5a5a0001, 0x00000001};
                  constexpr Guid IsActive{0x2f6e7455, 0x5fb82ac8};
                  const PrototypeId test = w.m.add_prototype({0x17d66d26, 0x726b7dec}, 0x00010000);  // "Test"
                  const BehaviorId b = w.m.add_block(w.script, test, "T");
                  w.m.behavior_mut(b)->function = Kernel{test, 0};
                  const ParamInId in = w.m.add_input_param(b, Int, "A");
                  const OperationId op1 = w.m.add_operation(w.script, {1, 1}, Int, Int, Int);
                  w.m.set_source_raw(in, w.m.operation(op1)->out);
                  const PrototypeId opp = w.m.add_prototype({0x2d5d6d01, 0x6a353eb0}, 0x00020000);  // "Op"
                  const BehaviorId op = w.m.add_block(w.script, opp, "Op");
                  w.m.behavior_mut(op)->function = Kernel{opp, 0};
                  for (const char* name : {"fct", "guid1", "guid2"})
                      w.m.add_local_param(op, Int, name);
                  const auto& values = w.interp.values();
                  RECK2_CHECK(t, reck2::lean::local_block(w.m, values, b));
                  RECK2_CHECK(t, !reck2::lean::local_block(w.m, values, op));  // no state: not told
                  // Another root's operation, or its input as op1's source:
                  // the call leaves its script.
                  const BehaviorId other = w.m.add_graph({}, "Other");
                  const OperationId op2 = w.m.add_operation(other, {1, 1}, Int, Int, Int);
                  w.m.set_source_raw(in, w.m.operation(op2)->out);
                  RECK2_CHECK(t, !reck2::lean::local_block(w.m, values, b));
                  w.m.set_source_raw(in, w.m.operation(op1)->out);
                  w.m.share_source_raw(w.m.operation(op1)->in1, w.m.operation(op2)->in1);
                  RECK2_CHECK(t, !reck2::lean::local_block(w.m, values, b));
                  w.m.set_source_raw(w.m.operation(op1)->in1, {});
                  RECK2_CHECK(t, reck2::lean::local_block(w.m, values, b));
                  w.m.operation_mut(op1)->operation = IsActive;
                  RECK2_CHECK(t, reck2::lean::signature_of(w.m, b) && !reck2::lean::local_block(w.m, values, b));
                  w.store.add_script(w.m, w.script);
                  const auto guid = [&w, op](Guid g) {
                      for (std::size_t k = 0; k < 2; ++k) {
                          const std::uint32_t d = k == 0 ? g.d1 : g.d2;
                          const std::uint8_t bytes[4] = {static_cast<std::uint8_t>(d), static_cast<std::uint8_t>(d >> 8),
                                                         static_cast<std::uint8_t>(d >> 16), static_cast<std::uint8_t>(d >> 24)};
                          w.store.set_value_raw(w.m.behavior(op)->local_params[k + 1], bytes);
                      }
                  };
                  guid({1, 1});
                  RECK2_CHECK(t, reck2::lean::local_block(w.m, values, op));
                  guid(IsActive);
                  RECK2_CHECK(t, !reck2::lean::local_block(w.m, values, op));
              });

    return suite.finish();
}
