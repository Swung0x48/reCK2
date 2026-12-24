#include "reck2/blocks/kernels.hpp"

#include <algorithm>
#include <iterator>
#include <string_view>
#include <utility>

#include "../classes/access.hpp"

namespace reck2::blocks {

const lean::BlockRow* row_of(const Kernel& kernel) {
    const lean::BlockRow* row = lean::block_row({kernel.guid.d1, kernel.guid.d2}, kernel.version);
    return row && row->kernel && std::string_view(row->kernel) == kernel.source && lean::holds_for(*row, kernel.name)
               ? row
               : nullptr;
}

Kernels::Kernels(program::Module& module, own::Nodes& nodes, const std::vector<Kernel>& all)
    : module_(module), nodes_(nodes) {
    std::copy_if(all.begin(), all.end(), std::back_inserter(kernels_), [](const Kernel& k) { return row_of(k); });
    module_.watch(*this);
    nodes_.follow(*this);
}

Kernels::~Kernels() {
    nodes_.unfollow(*this);
    module_.unwatch(*this);
    for (auto& [number, linked] : links_)
        take(linked);
}

Kernels::Linked& Kernels::link(::CKBehavior* block) {
    Linked& linked = links_[own::Access::id(block).index];
    linked.block = block;
    return linked;
}

bool Kernels::fill(Linked& linked) {
    // Not one that its block still runs with, nor one of a block that is gone.
    if (linked.opened || !linked.block)
        return false;
    forget(linked);
    linked.to_fill = false;
    ++counts_.filled;
    link_block(linked.block, linked);
    for (const program::Ref entry : linked.entries) {
        if (entry.index >= users_.size())
            users_.resize(entry.index + 1);
        users_[entry.index].push_back(&linked);
    }
    const Kernel* const kernel = kernel_of(kernels_, linked.block);
    if (!kernel || linked.block->GetOutputCount() > lean::KernelOutputs || !has_its_sources(*row_of(*kernel), linked.block))
        return false;
    linked.kernel = kernel->function;
    own::Access::link(*linked.block) = &linked;
    return true;
}

void Kernels::take(Linked& linked) {
    if (std::exchange(linked.to_fill, true) || !linked.kernel)
        return;
    linked.kernel = nullptr;
    ++counts_.taken;
    if (!linked.block)
        return;
    own::Access::link(*linked.block) = nullptr;
    if (linked.opened)  // what it has opened so far goes where it looks from now on
        leave_open(linked.block, std::exchange(*linked.opened, 0));
}

void Kernels::take_users(program::Ref entry) {
    if (entry.index < users_.size())
        for (Linked* const linked : users_[entry.index])
            take(*linked);
}

// The block may be the one that goes: nothing of its object is touched then.
void Kernels::freed(program::Ref entry) {
    if (const auto at = links_.find(entry.index); at != links_.end()) {
        at->second.block = nullptr;
        at->second.opened = nullptr;
    }
    take_users(entry);
}

void Kernels::moved(std::span<const program::Ref> entries) {
    for (const program::Ref entry : entries)
        if (module_.kind(entry) == program::Kind::Param)  // a table names no record
            take_users(entry);
}

void Kernels::forget(Linked& linked) {
    for (const program::Ref entry : linked.entries)
        std::erase(users_[entry.index], &linked);
    linked.entries.clear();
}

void Kernels::leave_open(::CKBehavior* block, std::uint64_t opened) {
    for (int i = 0; opened; ++i, opened >>= 1)
        if (opened & 1)
            block->::CKBehavior::ActivateOutput(i);
}

std::vector<::CKBehavior*> Kernels::stale() const {
    std::vector<::CKBehavior*> found;
    for (const auto& [number, linked] : links_) {
        if (!linked.kernel)
            continue;
        Link now;
        link_block(linked.block, now);
        const Kernel* const kernel = kernel_of(kernels_, linked.block);
        if (!kernel || kernel->function != linked.kernel || !linked.same(now))
            found.push_back(linked.block);
    }
    return found;
}

}  // namespace reck2::blocks
