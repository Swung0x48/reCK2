#pragma once

// Tier 1 (docs/spec/lean-code.md section 7): runs graph Executes on lean
// code, as the interpreter's Tier1. One Runner per VM, beside its
// interpreter; the interpreter asks it only after set_tier1, so tier 0 alone
// is the default.
//
// A root graph's Execute uses the unit lowered at the root's current
// structure version, lowering it again when the version moved; a sub-graph's
// Execute runs only under its root's current unit, otherwise tier 0 does it.
// After every call the root's version is compared again; when it moved, the
// rest of the graph's Execute is handed back to tier 0. A unit lives as long
// as an activation of one of its procedures holds it.

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <utility>

#include "reck2/interp/interpreter.hpp"
#include "reck2/lean/unit.hpp"
#include "reck2/program/ids.hpp"

namespace reck2::lean {

struct Counts {
    std::uint64_t roots = 0;                            // roots lowered (made or refused) for the first time
    std::uint64_t lowered = 0;                          // units made
    std::array<std::uint64_t, RefusalCount> refused{};  // lowerings refused, by reason
    std::uint64_t relowered = 0;  // lowerings of a root whose last lowering was at another version
    std::uint64_t dropped = 0;    // lowerings drop_units forgot
    std::uint64_t runs = 0;                             // graph Executes a procedure ran
    std::uint64_t hand_backs = 0;                       // of those, finished by tier 0
    std::uint64_t not_run = 0;                          // graph Executes left to tier 0 whole
};

class Runner final : public interp::Tier1 {
public:
    explicit Runner(interp::Interpreter& interp) : interp_(interp) {}
    Runner(const Runner&) = delete;
    Runner& operator=(const Runner&) = delete;

    interp::GraphRun run_graph(program::BehaviorId graph) override;

    // Forgets every lowering. Whoever writes the program past the edit
    // operations calls it after the write (docs/spec/lean-code.md section 6):
    // such a write may leave a root's structure version where it was. Never
    // called while a graph Executes.
    void drop_units();

    const Counts& counts() const { return counts_; }

private:
    // A root's last lowering: the version it was made at, and the unit (none:
    // refused or dropped).
    struct Lowered {
        std::uint32_t version = 0;
        std::shared_ptr<const Unit> unit;
        bool dropped = false;
    };
    using RootKey = std::pair<std::uint32_t, std::uint32_t>;  // the root's number and generation

    std::shared_ptr<const Unit> unit_for_root(program::BehaviorId root);
    std::shared_ptr<const Unit> current_unit(program::BehaviorId root) const;
    bool current(const Unit& u) const;
    interp::GraphRun execute(const Unit& u, const Procedure& p);

    interp::Interpreter& interp_;
    std::map<RootKey, Lowered> units_;
    Counts counts_;
};

}  // namespace reck2::lean
