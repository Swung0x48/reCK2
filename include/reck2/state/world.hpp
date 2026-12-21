#pragma once

// The world area (docs/spec/graph-bytecode.md 8.6; docs/impl/n2-world.md W3):
// the state scripts see that is not in a program entry, by CK_ID. A member of
// state::Store, so Store's copy, == and restore cover it; one per VM, nothing
// global. This step has the object rows (family obj); the other families come
// with their steps.
//
// A CK_ID is in one of three states: known (it has a row that exists), known
// absent (the trace said it does not exist or was deleted), or unknown (no
// record at all). CK_ID 0 is none of them: it is always NULL and takes no
// record (CK hands out CK_IDs from 1; CKObjectManager::GetObject never finds
// an object in slot 0).
//
// Addresses: a row stays where it is for the life of the World (std::map
// nodes never move and rows are never erased), so a pointer to it or to its
// name may be kept. A row's class and name never change once known (set_object
// refuses), because a handle's C++ class and its m_Name follow them for the
// handle's whole life.

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace reck2::state {

// A world object's row (family obj).
struct ObjectRow {
    bool exists = false;  // false: known absent
    // CKObject::GetClassID; 0 only for a row known absent from its first
    // record, which never had a class.
    std::uint32_t class_id = 0;
    std::optional<std::string> name;   // m_Name; NULL and "" differ
    std::uint32_t object_flags = 0;    // m_ObjectFlags
    std::vector<std::uint32_t> scripts;  // CKBeObject::m_ScriptArray, CK_IDs in order

    bool operator==(const ObjectRow&) const = default;
};

class World {
public:
    // The row of `id`: nullptr when unknown (and for 0); a row with exists
    // false when known absent.
    const ObjectRow* object(std::uint32_t id) const;

    // No record at all: a trace without world records (graph-bytecode.md 8.6:
    // those keep round two's H9 handles).
    bool empty() const { return objects_.empty(); }

    // A record of `id` from outside (the trace). With row.exists, an object
    // that exists: its row, which needs a class. Without, a known absent one:
    // only that is recorded, and a row that had a class and name keeps them.
    // False, and nothing changes, for CK_ID 0, an existing object of class 0,
    // and a class or name other than the ones the row already has.
    bool set_object(std::uint32_t id, const ObjectRow& row);

    // Store::restore: puts back the rest of every row of a copy, in place.
    // False, and nothing changes, unless the copy has the same CK_IDs with
    // the same class and name each.
    bool restore(const World& saved);

    bool operator==(const World&) const = default;

private:
    std::map<std::uint32_t, ObjectRow> objects_;  // by CK_ID
};

}  // namespace reck2::state
