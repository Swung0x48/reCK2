#pragma once

// The kernels of one context's blocks (docs/spec/block-table.md sections 3 and 5): who hangs the address tables on them
// and runs them.
//
//   Kernels kernels(module, nodes, all);
//   Kernels::Linked& of_block = kernels.link(block);  // once per instance
//   if (!kernels.run(of_block, result))               // each time
//       an ordinary call
//
// It hears of every edit, end and new place of what a table names (program::Watcher, own::Follower) and takes the table
// from its block at once; the next run fills it again. An entry that is freed is told by Module::free_entry, so whoever
// deletes objects has nothing to call. In the middle of a call the block goes on without its table, by the functions of
// its class, which are always right.

#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

#include "CKAll.h"

#include "reck2/blocks/view.hpp"
#include "reck2/lean/block_table.hpp"
#include "reck2/lean/kernel_call.hpp"
#include "reck2/own/nodes.hpp"
#include "reck2/program/program.hpp"

namespace reck2::blocks {

// The row whose kernel this is; null: the table names none.
const lean::BlockRow* row_of(const Kernel& kernel);

class Kernels final : public program::Watcher, public own::Follower {
public:
    // Of `all`, those the block table names.
    Kernels(program::Module& module, own::Nodes& nodes, const std::vector<Kernel>& all);
    // The blocks must be there still.
    ~Kernels();
    Kernels(const Kernels&) = delete;
    Kernels& operator=(const Kernels&) = delete;

    struct Linked : Link {
        ::CKBehavior* block = nullptr;  // null: gone
        CKBEHAVIORFCT stand_in = nullptr;  // runs in the place of its own function; null: none does
        bool to_fill = true;               // it has no kernel then either
    };

    // The block's table, at one address for as long as the block is there. stand_in: the function a pass has for the block.
    Linked& link(::CKBehavior* block, CKBEHAVIORFCT stand_in = nullptr);
    // Fills the block's table, which its class goes by from then on (CKBehavior). Whether it has a kernel as it is wired
    // now.
    bool ready(Linked& linked) {
        if (!linked.kernel && linked.to_fill)
            fill(linked);
        return linked.kernel != nullptr;
    }
    // An Execute of the block by its kernel; false: it has none, and nothing was done.
    bool run(Linked& linked, lean::KernelResult& result) {
        if (!ready(linked))
            return false;
        static_cast<view::CKBehavior*>(linked.block)->Run(result);
        return true;
    }
    // Opens the outputs in their words, for a caller that stops between a call and what follows from it.
    static void leave_open(::CKBehavior* block, std::uint64_t opened);

    struct Counts {
        std::uint64_t filled = 0;  // tables, of blocks with a kernel or without
        std::uint64_t taken = 0;   // tables taken away again
#ifdef RECK2_BEHAVIOR_DEBUG
        std::uint64_t bound = 0;   // fills that installed a kernel
#endif
    };
    const Counts& counts() const { return counts_; }
    // For tests: the blocks whose table is in use and unlike one made now, what a missed message leaves behind.
    std::vector<::CKBehavior*> stale() const;

    void edited(program::BehaviorId) override {}
    void changed(program::Ref entry) override { take_users(entry); }
    void freed(program::Ref entry) override;
    void moved(std::span<const program::Ref> entries) override;

private:
    // The kernel the block can run by as it is wired now; null: none.
    const Kernel* kernel_for(const Linked& linked) const;
    void fill(Linked& linked);
    void take(Linked& linked);
    void take_users(program::Ref entry);
    void forget(Linked& linked);

    program::Module& module_;
    own::Nodes& nodes_;
    std::vector<Kernel> kernels_;
    std::unordered_map<std::uint32_t, Linked> links_;  // by the block's entry number
    std::vector<std::vector<Linked*>> users_;          // by entry number: the tables made from it
    Counts counts_;
};

}  // namespace reck2::blocks
