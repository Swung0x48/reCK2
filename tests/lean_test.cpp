// Tier 1 against tier 0 (docs/impl/n3-compile.md C1, "怎么对" 1): each case
// builds the same toy program three times, runs it on tier 0 in one VM, on
// lean code in another and on lean code with forced exits (C4) in the third,
// and compares every frame's return value, the stores and the kernel calls.
// Each case also checks what tier 1 did (a procedure ran, a hand-back, a
// refusal, a tree built), so that a silent fall-back to tier 0 cannot pass.

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "reck2/interp/interpreter.hpp"
#include "reck2/interp/kernel.hpp"
#include "reck2/lean/derive.hpp"
#include "reck2/lean/runner.hpp"
#include "reck2/lean/signature.hpp"
#include "reck2/lean/unit.hpp"
#include "reck2/program/edit.hpp"
#include "reck2/program/flags.hpp"
#include "reck2/program/program.hpp"
#include "reck2/state/edits.hpp"
#include "reck2/state/store.hpp"
#include "reck2/value/types.hpp"
#include "test.hpp"

using namespace reck2::program;
using namespace reck2::interp;
using reck2::lean::Counts;
using reck2::lean::Refusal;
using reck2::state::Store;

namespace {

namespace bf = behavior_flags;
using Body = std::function<std::int32_t(BlockContext&)>;

constexpr Guid ToyGuid{0x70790001, 0x00000001};
// "Get Cell": a prototype with a signature row (lean-code.md section 11), so
// that a block of it running its prototype's own function makes local calls.
constexpr Guid LocalGuid{0x33b99f51, 0x07d95c45};
constexpr std::uint32_t LocalVersion = 0x00010000;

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
    std::optional<reck2::lean::Runner> lean;
    std::vector<std::string> log;
    std::function<void(int frame)> before_frame;
    int runs = 0;  // for kernels that act once
    PrototypeId toy = m.add_prototype(ToyGuid, 1);
    PrototypeId local = m.add_prototype(LocalGuid, LocalVersion);
    std::map<std::uint32_t, std::pair<std::string, Body>> local_bodies;  // by block entry number
    BehaviorId script;
    std::uint32_t next_host = 1;

    World() {
        script = m.add_graph({}, "Script");
        m.behavior_mut(script)->flags |= bf::Script;
        m.add_input(script, "In");
        kernels.add(LocalGuid, LocalVersion, [this](BlockContext& c) {
            const auto& [name, body] = local_bodies.find(c.block().index)->second;
            log.push_back(name);
            return body(c);
        });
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
    // The same, but its calls are local calls: its function is its
    // prototype's own, which has a signature row.
    BehaviorId local_block(BehaviorId graph, const std::string& name, int outs, Body body) {
        const BehaviorId b = m.add_block(graph, local, name);
        m.add_input(b, "In");
        for (int i = 0; i < outs; ++i)
            m.add_output(b, "Out");
        m.behavior_mut(b)->function = Kernel{local, 0};
        local_bodies[b.index] = {name, std::move(body)};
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

// Builds the program in three VMs, starts the scripts as a scene start does
// (activated with a reset), runs `frames` frames on tier 0, on tier 1 and on
// tier 1 with forced exits, and compares each frame's return value and
// store, and the kernel calls. Gives tier 1's counts, and its paths when
// asked.
Counts compare(reck2::test::Suite& t, const Build& build, int frames,
               std::vector<reck2::lean::GraphPaths>* paths = nullptr) {
    World w0;
    World w1;
    World w2;
    for (World* w : {&w0, &w1, &w2})
        build(*w);
    for (World* w : {&w1, &w2}) {
        w->lean.emplace(w->interp);
        w->interp.set_tier1(&*w->lean);
    }
    w2.lean->set_force_exits(true);
    for (World* w : {&w0, &w1, &w2}) {
        w->store.add_script(w->m, w->script);
        w->interp.activate(w->script, true, true);
    }
    for (int f = 0; f < frames; ++f) {
        const std::int32_t r0 = w0.frame(f);
        RECK2_CHECK(t, r0 == w1.frame(f) && r0 == w2.frame(f));
        RECK2_CHECK(t, w0.store == w1.store && w0.store == w2.store);
    }
    RECK2_CHECK(t, w0.log == w1.log && w0.log == w2.log);
    RECK2_CHECK(t, !w1.log.empty());
    if (paths)
        *paths = w1.lean->paths();
    return w1.lean->counts();
}

bool has_tree(const std::vector<reck2::lean::GraphPaths>& paths, BehaviorId graph) {
    return std::any_of(paths.begin(), paths.end(), [graph](const reck2::lean::GraphPaths& p) { return p.graph == graph; });
}

std::uint64_t refused(const Counts& c) {
    return c.refused[static_cast<std::size_t>(Refusal::OutsideVersion)];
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
                  RECK2_CHECK(t, c.lowered == 1 && c.runs == 1 && c.hand_backs == 0);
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
                  RECK2_CHECK(t, c.runs == 1 && c.hand_backs == 0);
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
                  RECK2_CHECK(t, c.runs == 3 && c.hand_backs == 0);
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
                  RECK2_CHECK(t, c.runs == 6 && c.hand_backs == 0);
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
                  RECK2_CHECK(t, c.runs >= 3 && c.hand_backs == 0 && c.not_run == 0);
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
        RECK2_CHECK(t, c.runs == 2 && c.hand_backs == 0);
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
                  RECK2_CHECK(t, c.runs == 2 && c.hand_backs == 0);
              });

    suite.run("a kernel edits its own graph: tier 0 finishes the Execute, the next one lowers again",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          // K delays its output's first link, to B, so B must not run
                          // now, which the unit lowered before the edit would not know.
                          // C and D then ping-pong into the loop limit, which tier 0
                          // reaches only if the hand-back gave it K's pop.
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
                  RECK2_CHECK(t, c.hand_backs == 1 && c.lowered == 2);
              });

    suite.run("a kernel edits a sibling sub-graph and executes it: tier 0 runs that sub-graph, then finishes "
              "the parent",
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
                  RECK2_CHECK(t, c.not_run == 1 && c.hand_backs == 1 && c.lowered == 2);
              });

    suite.run("a block RemoveSubBehavior took out, still a link's end, is outside the root's version: the root "
              "stays on tier 0 when its priority changes",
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
                          // Raises X's own version only; X now goes above Y, which
                          // a unit keeping X's old priority would not do.
                          w.before_frame = [&w, x](int f) {
                              if (f == 1)
                                  set_priority(w.m, x, 10);
                          };
                      },
                      2);
                  RECK2_CHECK(t, refused(c) == 1 && c.lowered == 0 && c.runs == 0 && c.not_run == 2);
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
        RECK2_CHECK(t, refused(c) == 0 && c.runs == 1);
    });

    suite.run("a link of the parent graph ends inside a sub-graph: the parent queues and runs the inner block; "
              "the parent is not closed and gets no tree",
              [](reck2::test::Suite& t) {
                  std::vector<reck2::lean::GraphPaths> paths;
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          const BehaviorId s = w.graph(w.script, "S");
                          const BehaviorId u = w.block(s, "U", 0, 0, pass);
                          const BehaviorId a = w.block(w.script, "A", 0, 1, pass);
                          w.link(w.script, w.in(w.script), w.in(a));
                          w.link(w.script, w.out(a), w.in(u));
                      },
                      1, &paths);
                  RECK2_CHECK(t, refused(c) == 0 && c.runs == 1);
                  RECK2_CHECK(t, c.not_closed == 1 && c.trees == 0 && paths.empty());
              });

    suite.run("a block in two children lists of one root (AddSubBehavior leaves the old list) runs from both; "
              "the graph it left is not closed and gets no tree",
              [](reck2::test::Suite& t) {
                  std::vector<reck2::lean::GraphPaths> paths;
                  BehaviorId g1;
                  const Counts c = compare(
                      t,
                      [&g1](World& w) {
                          g1 = w.graph(w.script, "G1");
                          const BehaviorId g2 = w.graph(w.script, "G2");
                          const BehaviorId x = w.block(g1, "X", 0, 0, pass);
                          add_sub_behavior(w.m, g2, x);
                          w.link(w.script, w.in(w.script), w.in(g1));
                          w.link(w.script, w.in(w.script), w.in(g2));
                          w.link(g1, w.in(g1), w.in(x));
                          w.link(g2, w.in(g2), w.in(x));
                      },
                      1, &paths);
                  RECK2_CHECK(t, refused(c) == 0 && c.runs == 3);
                  // The script and G2 are closed: a tree each, ending before
                  // their first (opaque) call.
                  RECK2_CHECK(t, c.not_closed == 1 && c.trees == 2 && paths.size() == 2 && !has_tree(paths, g1));
              });

    suite.run("an entry the procedure has no code for (a kernel wrote the stack) goes back to tier 0 unpopped",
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
                  RECK2_CHECK(t, c.runs == 1 && c.hand_backs == 1);
              });

    suite.run("paths: a polling block's frame repeats on a tree; an output never seen leaves through an exit, "
              "which is continued into a branch later frames run; that branch's guards at its branch point "
              "(a RESERVED0 bit, a second pop) stop a frame whose loop limit is too low",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          // A polls (stays active); in frames 3, 4 and 6 it
                          // fires its output, which queues B.
                          const BehaviorId a = w.local_block(w.script, "A", 1, [&w](BlockContext& ctx) {
                              ctx.activate_input(0, false);
                              if (++w.runs == 4 || w.runs == 5 || w.runs == 7)
                                  ctx.activate_output(0);
                              return block_result::ActivateNextFrame;
                          });
                          const BehaviorId b = w.local_block(w.script, "B", 0, pass);
                          w.link(w.script, w.in(w.script), w.in(a));
                          w.link(w.script, w.out(a), w.in(b));
                          // Frame 6 may pop once only: the continued branch
                          // needs two.
                          w.before_frame = [&w](int f) { w.interp.set_max_iterations(f == 6 ? 0 : 8000); };
                      },
                      7);
                  // Trees for the entry states of frames 0 and 1; frame 3
                  // continues the second at A's output; frames 2, 4 and 5 run
                  // on it; frame 6 leaves at the branch point (and breaks at
                  // the loop limit in the generic code).
                  using reck2::lean::ExitKind;
                  RECK2_CHECK(t, c.trees == 2 && c.continued == 1 && c.on_path == 3);
                  RECK2_CHECK(t, c.exits[static_cast<std::size_t>(ExitKind::Unseen)] == 1 &&
                                     c.exits[static_cast<std::size_t>(ExitKind::Guard)] == 1);
                  RECK2_CHECK(t, c.branch_guards == 2 && c.given_up == 0);
              });

    suite.run("paths: entry states that differ only in a link's countdown take different trees", [](reck2::test::Suite& t) {
        const Counts c = compare(
            t,
            [](World& w) {
                // P fires once; its delayed link reaches the script's own
                // output in frame 2 and the script goes inactive there, while
                // in frame 1 the list still holds it.
                const BehaviorId p = w.local_block(w.script, "P", 1, pass);
                w.m.add_output(w.script, "Out");
                w.link(w.script, w.in(w.script), w.in(p));
                w.link(w.script, w.out(p), w.out(w.script), 3);
            },
            4);
        RECK2_CHECK(t, c.trees == 4 && c.on_path == 0);
    });

    suite.run("paths: once a graph's budget is spent, an entry state no tree takes runs the generic code and "
              "builds nothing",
              [](reck2::test::Suite& t) {
                  using reck2::lean::BranchBudget;
                  constexpr int Frames = BranchBudget + 6;
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          // As above, with a countdown long enough for a new
                          // entry state in every frame.
                          const BehaviorId p = w.local_block(w.script, "P", 1, pass);
                          w.m.add_output(w.script, "Out");
                          w.link(w.script, w.in(w.script), w.in(p));
                          w.link(w.script, w.out(p), w.out(w.script), Frames);
                      },
                      Frames);
                  RECK2_CHECK(t, c.trees == BranchBudget && c.on_path == 0);
                  RECK2_CHECK(t, c.no_tree == Frames && c.over_budget == Frames - BranchBudget);
              });

    suite.run("paths: a local sub-graph's call stays on the parent's path; a test of its output after the call "
              "leaves through an exit that is continued",
              [](reck2::test::Suite& t) {
                  std::vector<reck2::lean::GraphPaths> paths;
                  BehaviorId script;
                  BehaviorId s;
                  const Counts c = compare(
                      t,
                      [&script, &s](World& w) {
                          script = w.script;
                          // S holds only a polling local block A, which fires
                          // S's output in frame 3; the script runs T on it.
                          s = w.graph(w.script, "S");
                          const BehaviorId a = w.local_block(s, "A", 1, [&w](BlockContext& ctx) {
                              ctx.activate_input(0, false);
                              if (++w.runs == 4)
                                  ctx.activate_output(0);
                              return block_result::ActivateNextFrame;
                          });
                          w.link(s, w.in(s), w.in(a));
                          w.link(s, w.out(a), w.out(s));
                          const BehaviorId tt = w.local_block(w.script, "T", 0, pass);
                          w.link(w.script, w.in(w.script), w.in(s));
                          w.link(w.script, w.out(s), w.in(tt));
                      },
                      6, &paths);
                  using reck2::lean::ExitKind;
                  RECK2_CHECK(t, has_tree(paths, script) && has_tree(paths, s) && paths.size() == 2);
                  RECK2_CHECK(t, c.on_path > 0 && c.continued > 0 && c.not_closed == 0 &&
                                     c.exits[static_cast<std::size_t>(ExitKind::Stop)] == 0);
              });

    suite.run("paths: a local call on a tree edits the graph: the tree hands the rest back to tier 0",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          // K polls; in frame 2, on the tree frame 1 built,
                          // it raises the root's version and fires B, which
                          // tier 0 finds only if the hand-back names K.
                          const BehaviorId b = w.local_block(w.script, "B", 0, pass);
                          const BehaviorId k = w.local_block(w.script, "K", 1, [&w, b](BlockContext& ctx) {
                              ctx.activate_input(0, false);
                              if (++w.runs == 3) {
                                  set_priority(w.m, b, 1);
                                  w.store.sync(w.m);
                                  ctx.activate_output(0);
                              }
                              return block_result::ActivateNextFrame;
                          });
                          w.link(w.script, w.in(w.script), w.in(k));
                          w.link(w.script, w.out(k), w.in(b));
                      },
                      5);
                  // Frames 0 and 1 build trees, frame 2 hands back from one,
                  // frame 3 builds under the new unit, frame 4 runs on it.
                  RECK2_CHECK(t, c.hand_backs == 1 && c.lowered == 2 && c.no_tree == 3 && c.trees == 3 &&
                                     c.on_path == 1);
              });

    suite.run("paths: a local call on a tree destroys a block with held-back writes and a new block takes its record: "
              "the hand-back leaves that one alone",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          // A fires every frame and queues B, then K above it.
                          // In frame 2, on a tree, K destroys B, whose ACTIVE,
                          // in-the-stack bit and input are held back, and adds N.
                          const BehaviorId a = w.local_block(w.script, "A", 1, [](BlockContext& ctx) {
                              ctx.activate_input(0, false);
                              ctx.activate_output(0);
                              return block_result::ActivateNextFrame;
                          });
                          const BehaviorId b = w.local_block(w.script, "B", 0, pass);
                          const BehaviorId k = w.local_block(w.script, "K", 0, [&w, b](BlockContext& ctx) {
                              if (++w.runs == 3) {
                                  const Ref gone[] = {b, w.in(b)};
                                  destroy(w.m, gone, true);
                                  w.store.sync(w.m);
                                  w.local_block(w.script, "N", 0, pass);
                                  w.store.sync(w.m);
                              }
                              return pass(ctx);
                          });
                          w.link(w.script, w.in(w.script), w.in(a));
                          w.link(w.script, w.out(a), w.in(b));
                          w.link(w.script, w.out(a), w.in(k));
                      },
                      5);
                  // Afterwards the link to B has a stale end: not closed.
                  RECK2_CHECK(t, c.trees == 2 && c.hand_backs == 1 && c.lowered == 2 && c.not_closed == 2);
              });

    suite.run("paths: the trees go on with the state a restore puts back", [](reck2::test::Suite& t) {
        const auto saved = std::make_shared<std::map<const World*, Store>>();
        const Counts c = compare(
            t,
            [&t, saved](World& w) {
                // A triggers itself every third frame; the restore is between
                // two of its runs, the snapshot from another countdown.
                const BehaviorId a = w.local_block(w.script, "A", 1, pass);
                w.link(w.script, w.in(w.script), w.in(a));
                w.link(w.script, w.out(a), w.in(a), 3);
                w.before_frame = [&t, &w, saved](int f) {
                    if (f == 5)
                        saved->try_emplace(&w, w.store);
                    if (f == 10)
                        RECK2_CHECK(t, w.store.restore(saved->at(&w)));
                };
            },
            14);
        RECK2_CHECK(t, c.lowered == 1 && c.trees == 4 && c.on_path == 10);
    });

    suite.run("held-back writes: an opaque call after them reads the state tier 0 has there", [](reck2::test::Suite& t) {
        const Counts c = compare(
            t,
            [](World& w) {
                // A and C poll; A fires O every frame. On a tree the scan's
                // writes, the stack and C's in-the-stack bit are held back
                // when O's pop ends the branch; O logs what it finds.
                const BehaviorId a = w.local_block(w.script, "A", 1, [](BlockContext& ctx) {
                    ctx.activate_input(0, false);
                    ctx.activate_output(0);
                    return block_result::ActivateNextFrame;
                });
                const BehaviorId cc = w.local_block(w.script, "C", 0, [](BlockContext& ctx) {
                    ctx.activate_input(0, false);
                    return block_result::ActivateNextFrame;
                });
                const LinkId to_c = w.link(w.script, w.in(w.script), w.in(cc));
                const BehaviorId o = w.block(w.script, "O", 0, 0, [&w, cc, to_c](BlockContext&) {
                    const auto& s = *w.store.behavior(w.script);
                    w.log.push_back(std::to_string(s.stack.size()) + " " +
                                    std::to_string(w.store.behavior(cc)->flags & bf::Reserved0) + " " +
                                    std::to_string(w.store.link(to_c)->old_flags));
                    return block_result::Ok;
                });
                w.link(w.script, w.in(w.script), w.in(a));
                w.link(w.script, w.out(a), w.in(o));
            },
            5);
        using reck2::lean::ExitKind;
        RECK2_CHECK(t, c.trees > 0 && c.exits[static_cast<std::size_t>(ExitKind::Stop)] >= 3);
    });

    suite.run("held-back writes: a ret writes what the store does not hold, an entry value a call changed included",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          // A polls itself through a delayed link, as Get Cell
                          // does: its call leaves it inactive with its output
                          // on, the tail's delayed walk sets ACTIVE and the
                          // input again, their entry values. Every other frame
                          // it fires B too, so the two branches leave the
                          // link to B with different bits; made first, it is
                          // first in the recipe. All in a sub-graph, whose ret
                          // the parent's path runs on from.
                          const BehaviorId s = w.graph(w.script, "S");
                          const BehaviorId a = w.local_block(s, "A", 2, [&w](BlockContext& ctx) {
                              ctx.activate_input(0, false);
                              ctx.activate_output(0);
                              if (++w.runs % 2 == 0)
                                  ctx.activate_output(1);
                              return block_result::Ok;
                          });
                          const BehaviorId b = w.local_block(s, "B", 0, pass);
                          w.link(s, w.m.behavior(a)->outputs[1], w.in(b));
                          w.link(s, w.in(s), w.in(a));
                          w.link(s, w.out(a), w.in(a), 1);
                          w.link(w.script, w.in(w.script), w.in(s));
                      },
                      7);
                  // Both graphs build trees in frames 0 and 1 and run on them
                  // after, but for the frame that continues S's.
                  RECK2_CHECK(t, c.continued == 1 && c.on_path == 9);
              });

    suite.run("held-back writes: a sub-graph's link from its output to its input is in the output's list, which the "
              "parent walks: the parent is not closed and holds nothing back",
              [](reck2::test::Suite& t) {
                  std::vector<reck2::lean::GraphPaths> paths;
                  BehaviorId g;
                  const Counts c = compare(
                      t,
                      [&g](World& w) {
                          // U fires G's output every other run: G runs twice
                          // in a frame, and the second scan clears the bit
                          // the parent set after the first.
                          g = w.graph(w.script, "G");
                          const BehaviorId u = w.local_block(g, "U", 1, [&w](BlockContext& ctx) {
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
                      4, &paths);
                  RECK2_CHECK(t, c.not_closed == 4 && paths.size() == 1 && has_tree(paths, g));
              });

    suite.run("held-back writes: a delayed link moved from a sub-graph to its parent while it counts down is still in "
              "the sub-graph's delayed list: neither graph is closed",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          // U polls and fires once. In frame 2 its link goes
                          // to the script, from X to Y; S's delayed walk
                          // still counts it down and starts Y in frame 5.
                          const BehaviorId s = w.graph(w.script, "S");
                          const BehaviorId u = w.local_block(s, "U", 1, [&w](BlockContext& ctx) {
                              ctx.activate_input(0, false);
                              if (++w.runs == 1)
                                  ctx.activate_output(0);
                              return block_result::ActivateNextFrame;
                          });
                          const BehaviorId x = w.local_block(w.script, "X", 1, pass);
                          const BehaviorId y = w.local_block(w.script, "Y", 0, pass);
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
                  // Neither graph is closed in the six frames after the move.
                  RECK2_CHECK(t, c.lowered == 2 && c.not_closed == 12);
              });

    suite.run("held-back writes: a branch continued after a write does not take the slot's guard for what the store "
              "holds",
              [](reck2::test::Suite& t) {
                  const Counts c = compare(
                      t,
                      [](World& w) {
                          // A polls itself through a delayed link: guarded
                          // ACTIVE, cleared by its call, set again by the
                          // tail's delayed walk, which is held back when the
                          // tail tests B. B stays active every other frame.
                          const BehaviorId b = w.local_block(w.script, "B", 0, [&w](BlockContext& ctx) {
                              ctx.activate_input(0, false);
                              return ++w.runs % 2 == 0 ? block_result::Ok : block_result::ActivateNextFrame;
                          });
                          const BehaviorId a = w.local_block(w.script, "A", 1, pass);
                          w.link(w.script, w.in(w.script), w.in(a));
                          w.link(w.script, w.in(w.script), w.in(b));
                          w.link(w.script, w.out(a), w.in(a), 1);
                          w.before_frame = [&w, b](int) { w.store.behavior(b)->flags |= bf::Active; };
                      },
                      8);
                  RECK2_CHECK(t, c.continued == 1 && c.on_path >= 4);
              });

    suite.run("paths: an execution that reaches the loop limit builds nothing", [](reck2::test::Suite& t) {
        const Counts c = compare(
            t,
            [](World& w) {
                const BehaviorId x = w.local_block(w.script, "X", 1, pass);
                const BehaviorId y = w.local_block(w.script, "Y", 1, pass);
                w.link(w.script, w.in(w.script), w.in(x));
                w.link(w.script, w.out(x), w.in(y));
                w.link(w.script, w.out(y), w.in(x));
                w.interp.set_max_iterations(3);
            },
            3);
        RECK2_CHECK(t, c.trees == 0 && c.given_up == 3 && c.no_tree == 3);
    });

    // Not a tier comparison: what a frame on paths throughout derives
    // (lean-code.md section 13), which C5's judge checks on traces.
    suite.run("derived change: a write is exact, a local call's own part may change, a test after the call is exact "
              "again; a sub-graph's branch takes its call's place, a test of the sub-graph's output there is not",
              [](reck2::test::Suite& t) {
                  using reck2::lean::Field;
                  World w;
                  // S holds a polling local block A.
                  const BehaviorId s = w.graph(w.script, "S");
                  const BehaviorId a = w.local_block(s, "A", 1, [](BlockContext& ctx) {
                      ctx.activate_input(0, false);
                      return block_result::ActivateNextFrame;
                  });
                  w.link(s, w.in(s), w.in(a));
                  w.link(w.script, w.in(w.script), w.in(s));
                  w.lean.emplace(w.interp);
                  w.interp.set_tier1(&*w.lean);
                  w.lean->set_derive(true);
                  w.store.add_script(w.m, w.script);
                  w.interp.activate(w.script, true, true);
                  // Frames 0 and 1 build trees (the inputs differ); frame 2 runs on them.
                  for (int f = 0; f < 2; ++f) {
                      w.frame(f);
                      RECK2_CHECK(t, !w.lean->take_ran());
                  }
                  w.frame(2);
                  const std::optional<reck2::lean::Ran> ran = w.lean->take_ran();
                  if (!RECK2_CHECK(t, ran && ran->subs.size() == 1))
                      return;
                  const std::optional<reck2::lean::Derived> d = reck2::lean::derive(*ran, w.m, w.interp.values());
                  if (!RECK2_CHECK(t, d.has_value()))
                      return;
                  const auto exact = [&d](Ref e, Field f) {
                      const auto it = d->exact.find({e, f});
                      return it == d->exact.end() ? -1 : it->second.value;
                  };
                  const auto may = [&d](Ref e, Field f) { return d->may.count({e, f}) == 1; };
                  // Written: A goes off the stack; both graphs stay active (A is).
                  RECK2_CHECK(t, exact(a, Field::Queued) == 0 && exact(s, Field::Active) == 1 &&
                                     exact(w.script, Field::Active) == 1);
                  RECK2_CHECK(t, d->exact.count({s, Field::Stack}) == 1 && d->exact.count({w.script, Field::Stack}) == 1);
                  // A's call; its output tested after it.
                  RECK2_CHECK(t, may(a, Field::Active) && may(a, Field::Waits) && may(w.in(a), Field::Io));
                  RECK2_CHECK(t, exact(w.out(a), Field::Io) == 0);
                  // Rest: the inputs read and not written; S's output, which S
                  // does not write, tested by the script after S's call.
                  for (const Ref io : {Ref(w.in(w.script)), Ref(w.in(s)), Ref(w.out(s))})
                      RECK2_CHECK(t, exact(io, Field::Io) == -1 && !may(io, Field::Io));
              });

    // Not a tier comparison: the signature table and the reach of a local
    // call (lean-code.md section 11), which C3's replay check uses.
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

    // Not a tier comparison: the read side of the signatures (C6): a call
    // reaching an operation of the operation table is opaque, whatever its
    // row; so is an Op whose operation cannot be told, and a call that reads
    // through another root's entries.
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
                  // an edit there does not raise this root's version.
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
