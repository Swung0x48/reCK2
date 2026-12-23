#pragma once

// The one owner of a context's block links in an engine (docs/spec/block-table.md
// section 3): it hangs an address table and a kernel on every block that has
// one, so that CK2's own Execute runs the kernel, and takes both away when
// patch 0105 says that a table is about to be wrong.
//
//   Links links(context, kernels);
//   context.SetScriptListener(&links);
//
// Between a message and the next Prepare a block runs its own function through
// CK, which is always right. Every call comes in the context's thread.

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "CKAll.h"
#include "CKScriptListener.h"

#include "reck2/blocks/view.hpp"

namespace reck2::blocks {

class Links final : public CKScriptListener {
public:
    // check: a test's mode. At every check-th Prepare each link is compared
    // with one made anew, and the kernels' calls are counted. 0: off.
    Links(CKContext& context, const std::vector<Kernel>& kernels, unsigned check = 0);
    // Takes every link away. The context must be there still, and tell nobody
    // of its end through this.
    ~Links();
    Links(const Links&) = delete;
    Links& operator=(const Links&) = delete;

    // The scripts are about to run: links the blocks that have none yet. None
    // while CK2 is profiling, so that what it times is its own.
    void Prepare() override;

    void Edited(CKObject* what) override;
    void Relocated(CKParameter* what) override { drop_users(what); }
    void Deleted(CKObject* what) override;
    void Read() override {}  // nothing is put off
    void Restored() override { drop_all(); }

    struct Counts {
        std::uint64_t linked = 0;   // links made
        std::uint64_t dropped = 0;  // of these, taken away again
        std::uint64_t refused = 0;  // blocks looked at that got no kernel for want of a source
        std::uint64_t link_ns = 0;  // making them, in Prepare
        std::uint64_t checks = 0, differences = 0, calls = 0;  // the test's
    };
    const Counts& counts() const { return counts_; }
    // The block of the first difference found.
    const std::string& first_difference() const { return first_difference_; }

private:
    // One block looked at. Refused ones have a link too, in here only: its
    // objects say when to look again.
    struct Linked : Link {
        view::BlockFunction kernel = nullptr;  // null: refused
        std::uint64_t* calls = nullptr;
    };
    using Table = std::unordered_map<CKBehavior*, std::unique_ptr<Linked>>;

    static int counted(const view::CKBehaviorContext& context);
    view::BlockFunction kernel_for(CKBehavior* block) const;
    std::unique_ptr<Linked> make(CKBehavior* block);
    void link(CKBehavior* block);
    void link_waiting();
    void drop(Table::iterator at, bool alive);
    void put_aside(std::unique_ptr<Linked> linked);
    void drop_users(CKObject* what);
    void drop_all();
    void check();

    CKContext& context_;
    std::vector<Kernel> kernels_;  // those the block table names
    unsigned check_every_;
    unsigned prepares_ = 0;
    Table links_;
    std::unordered_map<CKObject*, std::vector<CKBehavior*>> users_;  // object -> the blocks whose links name it
    std::vector<CK_ID> waiting_;                                     // to look at in the next Prepare
    bool all_ = true;                                                // every block is
    std::vector<std::unique_ptr<Linked>> dropped_;                   // freed by the next Prepare
    Counts counts_;
    std::string first_difference_;
};

}  // namespace reck2::blocks
