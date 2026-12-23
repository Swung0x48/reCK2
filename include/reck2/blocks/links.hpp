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

#include <bitset>
#include <cstddef>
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
    // announce: the context's listener is to hear Written (patch 0111) as it
    // does without kernels. They write by address, so before each call it is
    // told of every value the link names.
    Links(CKContext& context, const std::vector<Kernel>& kernels, unsigned check = 0, bool announce = false);
    // Takes every link away. The context must be there still, and tell nobody
    // of its end through this.
    ~Links();
    Links(const Links&) = delete;
    Links& operator=(const Links&) = delete;

    // The scripts are about to run: links the blocks that have none yet. No
    // block has one while CK2 is profiling, so that what it times is its own.
    void Prepare() override;

    // A message takes links from their blocks and no more: it may come in the
    // middle of a block, which goes on with the table it began with. The next
    // Prepare does the rest.
    void Edited(CKObject* what) override;
    void Relocated(CKParameter* what) override { take_from_users(what); }
    void Deleted(CKObject* what) override;
    void Read() override {}  // nothing is put off
    // Nothing a link is made of is state. Where a restore changes it all the
    // same, that is said as any other change, about the object.
    void Restored() override {}

    struct Counts {
        std::uint64_t linked = 0;   // links made
        std::uint64_t taken = 0;    // of these, taken away again
        std::uint64_t refused = 0;  // blocks looked at that got no kernel for want of a source
        std::uint64_t link_ns = 0;  // making them, in Prepare
        std::uint64_t checks = 0, differences = 0, calls = 0;  // the test's
    };
    const Counts& counts() const { return counts_; }
    // The block of the first difference found.
    const std::string& first_difference() const { return first_difference_; }

private:
    // One block looked at. A refused one has a link too, in here only: its
    // objects say when to look again. The first of them is the block.
    struct Linked : Link {
        view::BlockFunction kernel = nullptr;  // null: refused
        Links* owner = nullptr;
        std::vector<CKParameter*> announced;
        bool taken = false;  // from the block, which may be gone since
    };

    // In the place of a kernel when its calls are counted or announced.
    static int attended(const view::CKBehaviorContext& context);
    static std::size_t bit_of(const CKObject* object);
    view::BlockFunction kernel_for(CKBehavior* block) const;
    void link(CKBehavior* block);
    void link_waiting();
    void take(Linked& linked);
    void take_from_users(CKObject* what);
    void take_all();
    void forget(Linked& linked);
    void check();

    CKContext& context_;
    std::vector<Kernel> kernels_;  // those the block table names
    unsigned check_every_;
    bool announce_;
    unsigned prepares_ = 0;
    std::unordered_map<CKObject*, std::unique_ptr<Linked>> links_;  // by block
    std::unordered_map<CKObject*, std::vector<Linked*>> users_;     // object -> the links that name it
    std::bitset<1 << 16> named_;     // by bit_of, the keys of users_ and a few more: most messages are about none
    std::vector<Linked*> taken_;     // to forget in the next Prepare
    std::vector<CK_ID> waiting_;     // to look at there
    bool all_ = true;                // forget every link, look at every block
    Counts counts_;
    std::string first_difference_;
};

}  // namespace reck2::blocks
