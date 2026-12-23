#include "reck2/blocks/links.hpp"

#include <algorithm>
#include <chrono>
#include <iterator>
#include <utility>

#include "reck2/blocks/call.hpp"

namespace reck2::blocks {

namespace {

bool every_input_has_a_source(CKBehavior* block) {
    for (int i = 0; i < block->GetInputParameterCount(); ++i)
        if (!block->GetInputParameter(i)->GetRealSource())
            return false;
    return true;
}

bool same(const Link& a, const Link& b) {
    return a.inputs == b.inputs && a.outputs == b.outputs && a.locals == b.locals && a.in_ports == b.in_ports &&
           a.out_ports == b.out_ports && a.operands == b.operands && a.ports == b.ports && a.all_copies == b.all_copies &&
           a.target == b.target && a.target_class == b.target_class && a.objects == b.objects;
}

}  // namespace

Links::Links(CKContext& context, const std::vector<Kernel>& kernels, unsigned check) : context_(context), check_every_(check) {
    std::copy_if(kernels.begin(), kernels.end(), std::back_inserter(kernels_), [](const Kernel& k) { return row_of(k); });
}

Links::~Links() {
    drop_all();
}

void Links::Prepare() {
    dropped_.clear();
    if (context_.IsProfilingEnable())
        return;
    if (all_ || !waiting_.empty())
        link_waiting();
    if (check_every_ && ++prepares_ % check_every_ == 0)
        check();
}

void Links::Edited(CKObject* what) {
    if (!what)
        return drop_all();
    drop_users(what);
    if (what->GetClassID() == CKCID_BEHAVIOR)
        waiting_.push_back(what->GetID());  // it may be a block now, or have another function
}

void Links::Deleted(CKObject* what) {
    // By its address only: there is no block left to take a link from.
    if (const auto at = links_.find(static_cast<CKBehavior*>(what)); at != links_.end())
        drop(at, false);
    drop_users(what);
}

// The kernel of the function the block has now, if it may run.
view::BlockFunction Links::kernel_for(CKBehavior* block) const {
    const Kernel* const kernel = kernel_of(kernels_, block);
    if (!kernel || (row_of(*kernel)->is(lean::block::NeedsSources) && !every_input_has_a_source(block)))
        return nullptr;
    return kernel->function;
}

std::unique_ptr<Links::Linked> Links::make(CKBehavior* block) {
    auto linked = std::make_unique<Linked>();
    static_cast<Link&>(*linked) = std::move(*link_block(block));
    linked->kernel = kernel_for(block);
    linked->calls = &counts_.calls;
    return linked;
}

int Links::counted(const view::CKBehaviorContext& context) {
    const auto& linked = *static_cast<const Linked*>(context.Behavior->GetBlockLink());
    ++*linked.calls;
    return linked.kernel(context);
}

void Links::link(CKBehavior* block) {
    if (!kernel_of(kernels_, block) || links_.contains(block))
        return;
    const auto& linked = links_[block] = make(block);
    for (CKObject* object : linked->objects)
        users_[object].push_back(block);
    if (!linked->kernel) {
        ++counts_.refused;
        return;
    }
    ++counts_.linked;
    block->SetBlockLink(linked.get(), reinterpret_cast<CKBEHAVIORFCT>(check_every_ ? counted : linked->kernel));
}

void Links::link_waiting() {
    const auto start = std::chrono::steady_clock::now();
    std::vector<CK_ID> blocks = std::exchange(waiting_, {});
    if (std::exchange(all_, false)) {
        const int count = context_.GetObjectsCountByClassID(CKCID_BEHAVIOR);
        const CK_ID* const ids = context_.GetObjectsListByClassID(CKCID_BEHAVIOR);
        blocks.assign(ids, ids + count);
    }
    for (const CK_ID id : blocks)
        if (CKObject* const block = context_.GetObject(id); block && block->GetClassID() == CKCID_BEHAVIOR)
            link(static_cast<CKBehavior*>(block));
    counts_.link_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count();
}

void Links::drop(Table::iterator at, bool alive) {
    CKBehavior* const block = at->first;
    for (CKObject* object : at->second->objects) {
        const auto users = users_.find(object);
        std::erase(users->second, block);
        if (users->second.empty())
            users_.erase(users);
    }
    if (alive)
        unlink(block);
    put_aside(std::move(at->second));
    links_.erase(at);
}

// Until the next Prepare: a block may be running on it.
void Links::put_aside(std::unique_ptr<Linked> linked) {
    counts_.dropped += linked->kernel != nullptr;
    dropped_.push_back(std::move(linked));
}

void Links::drop_users(CKObject* what) {
    const auto users = users_.find(what);
    if (users == users_.end())
        return;
    for (CKBehavior* block : std::vector(users->second)) {
        waiting_.push_back(block->GetID());
        drop(links_.find(block), true);
    }
}

void Links::drop_all() {
    for (auto& [block, linked] : links_) {
        unlink(block);
        put_aside(std::move(linked));
    }
    links_.clear();
    users_.clear();
    all_ = true;
}

// What a missed message leaves behind: a link in use unlike one made now, or a
// block that has a kernel by now and was not looked at.
void Links::check() {
    ++counts_.checks;
    const int count = context_.GetObjectsCountByClassID(CKCID_BEHAVIOR);
    const CK_ID* const ids = context_.GetObjectsListByClassID(CKCID_BEHAVIOR);
    for (int i = 0; i < count; ++i) {
        const auto block = static_cast<CKBehavior*>(context_.GetObject(ids[i]));
        const auto at = links_.find(block);
        const bool good = at == links_.end() ? !kernel_of(kernels_, block)
                                             : kernel_of(kernels_, block) && at->second->kernel == kernel_for(block) &&
                                                   block->GetBlockLink() == (at->second->kernel ? at->second.get() : nullptr) &&
                                                   same(*at->second, *link_block(block));
        if (!good && counts_.differences++ == 0)
            first_difference_ = block->GetName() ? block->GetName() : "";
    }
}

}  // namespace reck2::blocks
