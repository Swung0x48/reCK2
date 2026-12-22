#include "reck2/interp/manager.hpp"

#include <algorithm>

#include "reck2/program/sort.hpp"

namespace reck2::interp {

using program::BehaviorId;

// --- NextFrameTable: XSHashTable (VxMath/include/XSHashTable.h) -------------

// XSHashTable::XFindPos with XHashFun<CK_ID> (the key cast to int) and XIndex
// (key & (size - 1)): the bucket holding `id`, or the first free one after
// it. Without Remove there are no deleted buckets, and the load factor keeps
// a free one.
std::size_t NextFrameTable::find_pos(std::uint32_t id) const {
    std::size_t i = id & (buckets_.size() - 1);
    while (buckets_[i].occupied && buckets_[i].id != id)
        i = (i + 1) % buckets_.size();
    return i;
}

// XSHashTable::Insert(key, o, TRUE) of a key that is not in the table, with
// the rehash test that follows it: m_Threshold is (int)(size * 0.75), which
// is exact for the power-of-two sizes.
void NextFrameTable::insert(std::uint32_t id, std::int32_t count) {
    buckets_[find_pos(id)] = {true, id, count};
    ++occupation_;
    ++count_;
    if (occupation_ >= buckets_.size() / 4 * 3)
        rehash(buckets_.size() * 2);
}

// XSHashTable::Rehash: the old buckets go in again in bucket order.
void NextFrameTable::rehash(std::size_t size) {
    std::vector<Bucket> old(size);
    old.swap(buckets_);
    occupation_ = 0;
    count_ = 0;
    for (const Bucket& b : old)
        if (b.occupied)
            insert(b.id, b.count);
}

void NextFrameTable::add(std::uint32_t id, std::int32_t delta) {
    Bucket& b = buckets_[find_pos(id)];
    if (b.occupied)
        b.count += delta;
    else
        insert(id, delta);
}

void NextFrameTable::clear() {
    for (Bucket& b : buckets_)
        b.occupied = false;
    occupation_ = 0;
    count_ = 0;
}

std::vector<std::pair<std::uint32_t, std::int32_t>> NextFrameTable::entries() const {
    std::vector<std::pair<std::uint32_t, std::int32_t>> out;
    for (const Bucket& b : buckets_)
        if (b.occupied)
            out.emplace_back(b.id, b.count);
    return out;
}

// --- BehaviorManager ----------------------------------------------------------

std::int32_t BehaviorManager::priority(std::uint32_t id) const {
    const auto it = known_.find(id);
    return it != known_.end() ? it->second.priority : 0;
}

const std::vector<BehaviorId>& BehaviorManager::scripts(std::uint32_t id) const {
    static const std::vector<BehaviorId> none;
    const auto it = known_.find(id);
    return it != known_.end() ? it->second.scripts : none;
}

// CKBeObject::ResetExecutionTime: every script's CKBehavior::ResetExecutionTime.
void BehaviorManager::reset_execution_time(std::uint32_t id) {
    for (const BehaviorId s : scripts(id))
        interp_.reset_execution_time(s);
}

// CKBehaviorManager::ManageObjectsActivity: the table in its order; an
// object with a negative count leaves the list (order kept, XArray::Remove)
// after ResetExecutionTime, one with a positive count is appended unless it
// is there (AddIfNotHere). The table is cleared, and the list sorted by
// descending priority (CKBeObject::BeObjectPrioritySort, through XArray::Sort,
// which is ck_qsort) when an object was appended.
void BehaviorManager::manage_objects_activity() {
    if (next_.empty())
        return;
    bool changed = false;
    for (const auto& [id, count] : next_.entries()) {
        if (!known(id))
            continue;
        const auto at = std::find(objects_.begin(), objects_.end(), id);
        if (count < 0) {
            reset_execution_time(id);
            if (at != objects_.end())
                objects_.erase(at);
        } else if (count > 0 && at == objects_.end()) {
            objects_.push_back(id);
            changed = true;
        }
    }
    next_.clear();
    if (changed) {
        // obj2->GetPriority() - obj1->GetPriority() as CK's int subtraction
        // computes it (wrapping, without the overflow being undefined here).
        program::ck_qsort(objects_, [this](std::uint32_t a, std::uint32_t b) {
            return static_cast<std::int32_t>(static_cast<std::uint32_t>(priority(b)) -
                                             static_cast<std::uint32_t>(priority(a)));
        });
    }
}

// CKBehaviorManager::Execute: DeltaTime, ManageObjectsActivity, then the
// activation pass over every object of the list and every one of its scripts.
std::vector<BehaviorId> BehaviorManager::begin_pass(float delta) {
    interp_.set_delta_time(delta);
    manage_objects_activity();
    std::vector<BehaviorId> acted;
    for (std::size_t o = 0; o < objects_.size(); ++o) {
        const std::vector<BehaviorId>& list = scripts(objects_[o]);
        for (std::size_t i = 0; i < list.size(); ++i)  // re-read: Activate may change the list in CK
            if (interp_.apply_next_frame(list[i]))
                acted.push_back(list[i]);
    }
    std::vector<BehaviorId> active;
    for (const std::uint32_t id : objects_)
        for (const BehaviorId script : scripts(id))
            if (interp_.is_active(script))
                active.push_back(script);
    interp_.prepare(active);
    object_ = 0;
    entered_ = false;
    return acted;
}

std::optional<BehaviorId> BehaviorManager::next_script() {
    while (object_ < objects_.size()) {
        const std::uint32_t id = objects_[object_];
        if (!entered_) {
            entered_ = true;
            count_ = scripts(id).size();  // CKBeObject::ExecuteBehaviors takes the count once
            script_ = 0;
            executed_ = false;
        }
        while (script_ < count_) {
            const std::vector<BehaviorId>& list = scripts(id);
            const std::size_t i = script_++;
            if (i < list.size() && interp_.is_active(list[i])) {
                executed_ = true;
                return list[i];
            }
        }
        if (!executed_)
            remove_object_next_frame(id);
        ++object_;
        entered_ = false;
    }
    return std::nullopt;
}

}  // namespace reck2::interp
