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

Links::Links(CKContext& context, const std::vector<Kernel>& kernels, unsigned check, bool announce)
    : context_(context), check_every_(check), announce_(announce) {
    std::copy_if(kernels.begin(), kernels.end(), std::back_inserter(kernels_), [](const Kernel& k) { return row_of(k); });
}

Links::~Links() {
    take_all();
}

void Links::Prepare() {
    if (context_.IsProfilingEnable())
        return take_all();
    if (all_ || !taken_.empty() || !waiting_.empty())
        link_waiting();
    if (check_every_ && ++prepares_ % check_every_ == 0)
        check();
}

void Links::Edited(CKObject* what) {
    if (!what)
        return take_all();
    take_from_users(what);
    if (!all_ && what->GetClassID() == CKCID_BEHAVIOR)
        waiting_.push_back(what->GetID());  // it may be a block now, or have another function
}

void Links::Deleted(CKObject* what) {
    // There is no block left to take a link from, only its address.
    if (const auto at = links_.find(what); at != links_.end() && !at->second->taken) {
        at->second->taken = true;
        counts_.taken += at->second->kernel != nullptr;
        taken_.push_back(at->second.get());
    }
    take_from_users(what);
}

// The kernel of the function the block has now, if it may run.
view::BlockFunction Links::kernel_for(CKBehavior* block) const {
    const Kernel* const kernel = kernel_of(kernels_, block);
    if (!kernel || (row_of(*kernel)->is(lean::block::NeedsSources) && !every_input_has_a_source(block)))
        return nullptr;
    return kernel->function;
}

int Links::attended(const view::CKBehaviorContext& context) {
    const auto& linked = *static_cast<const Linked*>(context.Behavior->GetBlockLink());
    ++linked.owner->counts_.calls;
    for (CKParameter* value : linked.announced)
        linked.owner->context_.GetScriptListener()->Written(value);
    return linked.kernel(context);
}

std::size_t Links::bit_of(const CKObject* object) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(object)) * 0x9e3779b97f4a7c15u >> 48;
}

void Links::link(CKBehavior* block) {
    if (!kernel_of(kernels_, block) || links_.contains(block))
        return;
    Linked& linked = *(links_[block] = std::make_unique<Linked>());
    static_cast<Link&>(linked) = std::move(*link_block(block));
    for (CKObject* object : linked.objects) {
        users_[object].push_back(&linked);
        named_.set(bit_of(object));
    }
    linked.kernel = kernel_for(block);
    if (!linked.kernel) {
        ++counts_.refused;
        return;
    }
    ++counts_.linked;
    linked.owner = this;
    if (announce_)
        for (CKObject* object : linked.objects)
            if (CKIsChildClassOf(object, CKCID_PARAMETER))
                linked.announced.push_back(static_cast<CKParameter*>(object));
    block->SetBlockLink(&linked, reinterpret_cast<CKBEHAVIORFCT>(check_every_ || announce_ ? attended : linked.kernel));
}

void Links::link_waiting() {
    const auto start = std::chrono::steady_clock::now();
    if (all_) {
        links_.clear();
        users_.clear();
        named_.reset();
        const int count = context_.GetObjectsCountByClassID(CKCID_BEHAVIOR);
        const CK_ID* const ids = context_.GetObjectsListByClassID(CKCID_BEHAVIOR);
        waiting_.assign(ids, ids + count);
        all_ = false;
    } else {
        for (Linked* linked : taken_)
            forget(*linked);
    }
    taken_.clear();
    for (const CK_ID id : waiting_)
        if (CKObject* const block = context_.GetObject(id); block && block->GetClassID() == CKCID_BEHAVIOR)
            link(static_cast<CKBehavior*>(block));
    waiting_.clear();
    counts_.link_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count();
}

void Links::take(Linked& linked) {
    if (linked.taken)
        return;
    linked.taken = true;
    if (linked.kernel) {
        ++counts_.taken;
        unlink(static_cast<CKBehavior*>(linked.objects.front()));
    }
}

void Links::take_from_users(CKObject* what) {
    if (all_ || !named_.test(bit_of(what)))
        return;
    const auto users = users_.find(what);
    if (users == users_.end())
        return;
    for (Linked* linked : users->second) {
        if (linked->taken)
            continue;
        take(*linked);
        taken_.push_back(linked);
        waiting_.push_back(linked->objects.front()->GetID());
    }
}

void Links::take_all() {
    if (all_)
        return;
    for (const auto& [block, linked] : links_)
        take(*linked);
    all_ = true;
}

// By addresses only: the objects may be gone.
void Links::forget(Linked& linked) {
    for (CKObject* object : linked.objects) {
        const auto users = users_.find(object);
        std::erase(users->second, &linked);
        if (users->second.empty())
            users_.erase(users);
    }
    links_.erase(linked.objects.front());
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
