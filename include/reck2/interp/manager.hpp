#pragma once

// The behaviour manager: the world part of a frame that decides which root
// scripts run and in what order (Ballanced CK2/src/CKBehaviorManager.cpp and
// CKBeObject::ExecuteBehaviors; docs/notes/ck-scheduling.md 1.1 to 1.3, spec
// docs/spec/graph-bytecode.md section 8.5). One per VM, next to its
// interpreter; it holds no global state.
//
// Objects are behavioural objects (CKBeObject) by CK_ID: world objects, not
// entries of the module. Of each the manager keeps what it reads, its
// priority (CKBeObject::GetPriority) and its script list (GetScript), and
// whoever owns the objects keeps those in step (set_priority, set_scripts).
// An object it has no record of counts as gone: CK skips a next-frame entry
// whose object CKContext::GetObject no longer finds.
//
// The execution loop goes one script at a time (next_script): the caller
// executes the script it returns, then asks for the next one, so a caller
// that executes scripts its own way (the oracle replay plays them from
// records) follows the same loop at the same moments.
//
// Not here, because nothing calls them yet: CKBehaviorManager::AddObject and
// RemoveAllObjects, the sort in CKBeObject::SetPriority, SequenceDeleted (and
// with it the table's deleted buckets), characters (CKCharacter's
// ProcessAnimation and their exemption from RemoveObjectNextFrame: the
// manager does not know classes). set_objects installs a list as CK holds it.
//
// What CK leaves undefined is defined here:
// - a script list changed while a pass walks it: the passes read it by
//   position as CK does (the activation pass re-reads the count, the
//   execution loop takes it once per object), and the object list is read by
//   position too, where CK's iterator would dangle after a reallocation.

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

#include "reck2/interp/interpreter.hpp"
#include "reck2/program/ids.hpp"

namespace reck2::interp {

// CKBehaviorManager::m_BeObjectNextFrame, an XSHashTable<int, CK_ID>
// (VxMath/include/XSHashTable.h), step for step where the order of its
// entries shows: open addressing, linear probing from key & (size - 1), 8
// buckets at first, doubled (the old buckets re-inserted in bucket order) as
// soon as the buckets taken since the last Clear reach three quarters of the
// size; Clear frees the buckets and keeps the size. It is iterated in bucket
// order, so the order depends on every insert since the context began.
class NextFrameTable {
public:
    // CKBehaviorManager::AddObjectNextFrame (+1) / RemoveObjectNextFrame (-1):
    // Insert(id, delta, FALSE), else FindPtr(id) += delta.
    void add(std::uint32_t id, std::int32_t delta);
    void clear();
    bool empty() const { return count_ == 0; }
    // The entries in iteration order: CK_ID, net count.
    std::vector<std::pair<std::uint32_t, std::int32_t>> entries() const;

private:
    struct Bucket {
        bool occupied = false;
        std::uint32_t id = 0;
        std::int32_t count = 0;
    };
    std::size_t find_pos(std::uint32_t id) const;  // XFindPos (the table is never full)
    void insert(std::uint32_t id, std::int32_t count);
    void rehash(std::size_t size);

    std::vector<Bucket> buckets_ = std::vector<Bucket>(8);
    std::size_t occupation_ = 0;  // m_Occupation
    std::size_t count_ = 0;       // m_Count
};

class BehaviorManager {
public:
    explicit BehaviorManager(Interpreter& interp) : interp_(interp) {}
    BehaviorManager(const BehaviorManager&) = delete;
    BehaviorManager& operator=(const BehaviorManager&) = delete;

    // The object list (m_BeObjects) as CK holds it, unsorted.
    void set_objects(std::vector<std::uint32_t> ids) { objects_ = std::move(ids); }
    const std::vector<std::uint32_t>& objects() const { return objects_; }
    // An object's priority and script list, as the world holds them.
    void set_priority(std::uint32_t id, std::int32_t priority) { known_[id].priority = priority; }
    void set_scripts(std::uint32_t id, std::vector<program::BehaviorId> scripts) {
        known_[id].scripts = std::move(scripts);
    }
    std::int32_t priority(std::uint32_t id) const;
    // Whether the manager has a record of the object (else it counts as gone).
    bool known(std::uint32_t id) const { return known_.count(id) != 0; }
    const std::vector<program::BehaviorId>& scripts(std::uint32_t id) const;

    // CKBehaviorManager::AddObjectNextFrame / RemoveObjectNextFrame.
    void add_object_next_frame(std::uint32_t id) { next_.add(id, 1); }
    void remove_object_next_frame(std::uint32_t id) { next_.add(id, -1); }
    std::vector<std::pair<std::uint32_t, std::int32_t>> next_frame() const { return next_.entries(); }

    // CKBehaviorManager::PreProcess.
    void begin_frame() { interp_.begin_frame(); }

    // CKBehaviorManager::Execute up to its execution loop: the frame time
    // into the shared behaviour context, ManageObjectsActivity, the
    // activation pass. The scripts active then are given to the graph executor
    // to prepare (Interpreter::prepare). Returns the scripts the activation pass activated or
    // deactivated, in its order; the execution loop starts at the first
    // object.
    std::vector<program::BehaviorId> begin_pass(float delta);

    // The execution loop of CKBehaviorManager::Execute, with
    // CKBeObject::ExecuteBehaviors: the next script that is active when the
    // loop reaches it, for the caller to execute before it asks again; none
    // at the end of the pass. An object none of whose scripts the loop
    // returned gets RemoveObjectNextFrame as the loop leaves it.
    std::optional<program::BehaviorId> next_script();

private:
    struct BeObject {
        std::int32_t priority = 0;
        std::vector<program::BehaviorId> scripts;
    };

    void manage_objects_activity();
    void reset_execution_time(std::uint32_t id);

    Interpreter& interp_;
    std::map<std::uint32_t, BeObject> known_;  // by CK_ID
    std::vector<std::uint32_t> objects_;
    NextFrameTable next_;

    // Where the execution loop is: the object, its script count taken when
    // the loop entered it, the next script and whether one of its scripts
    // was returned.
    std::size_t object_ = 0;
    bool entered_ = false;
    std::size_t count_ = 0;
    std::size_t script_ = 0;
    bool executed_ = false;
};

}  // namespace reck2::interp
