#pragma once

// The world area (docs/spec/graph-bytecode.md 8.6; docs/impl/n2-world.md W3):
// the state scripts see that is not in a program entry, by CK_ID. A member of
// state::Store, so Store's copy, == and restore cover it; one per VM, nothing
// global. Families so far: the object rows (obj, W3), the entity transforms
// (ent, W4; their boxes W7), the mesh boxes (mesh, W7), the groups (grp, W5),
// the data arrays (arr, W5), the keyboard bytes (key, W6) and the TT Toolbox
// time manager's fields (ttime, W6); the others come with their steps.
//
// A CK_ID is in one of three states: known (it has a row that exists), known
// absent (the trace said it does not exist or was deleted), or unknown (no
// record at all). CK_ID 0 is none of them: it is always NULL and takes no
// record (CK hands out CK_IDs from 1; CKObjectManager::GetObject never finds
// an object in slot 0).
//
// Addresses: an object, entity, group or array row stays where it is for the
// life of the World (std::map nodes never move and these rows are never
// erased), so a pointer to it, to its name or to an entity's matrix or box
// may be kept; restore replaces the mesh rows and the key bytes. A row's class and name
// never change once known (set_object refuses), because a handle's C++ class
// and its m_Name follow them for the handle's whole life. The words of an
// array's string cells point at the array's own strings, so copy, restore
// and every string write point them again (ArrayRow).

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <optional>
#include <string>
#include <string_view>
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

// A 4x4 matrix in VxMatrix's layout (four rows of four floats), 16-byte
// aligned; the handle layer hands it out as a const VxMatrix& (src/ck checks
// the layout). == compares the bits.
struct Matrix {
    alignas(16) float m[4][4] = {};

    bool operator==(const Matrix& o) const { return std::memcmp(m, o.m, sizeof m) == 0; }
};

// An axis-aligned box in VxBbox's layout (the maximum corner first), which
// src/ck checks. == compares the bits.
struct Box {
    float max[3] = {};
    float min[3] = {};

    bool operator==(const Box& o) const { return std::memcmp(this, &o, sizeof *this) == 0; }
};

// The moveable flags the render manager's moved-entity list decides
// (VX_MOVEABLE_HASMOVED, VX_MOVEABLE_RESERVED2): set by the propagation as
// the render engine does, but not modelled, so == leaves them out
// (graph-bytecode.md 8.6).
inline constexpr std::uint32_t UnmodelledMoveableFlags = 0x00020000u | 0x40000000u;

// An entity's transform and boxes (family ent): what RCK3dEntity keeps. The
// inverse is state, not a cache: whether it was valid when the entity moved
// decides later bits (graph-bytecode.md 8.6), so it and its valid bit
// (VX_MOVEABLE_INVERSEWORLDMATVALID in moveable_flags) are compared and
// restored like the rest; so are the boxes and their two bits.
struct EntityRow {
    Matrix local;
    Matrix world;
    Matrix inverse_world;
    std::uint32_t moveable_flags = 0;
    std::uint32_t parent = 0;              // CK_ID, 0 for none
    std::vector<std::uint32_t> children;   // CK_IDs in child order
    std::uint32_t mesh = 0;                // the current mesh's CK_ID, 0 for none
    bool skinned = false;                  // has a skin (only read)
    Box local_box;
    Box world_box;

    bool operator==(const EntityRow& o) const {
        return local == o.local && world == o.world && inverse_world == o.inverse_world &&
               (moveable_flags & ~UnmodelledMoveableFlags) == (o.moveable_flags & ~UnmodelledMoveableFlags) &&
               parent == o.parent && children == o.children && mesh == o.mesh && skinned == o.skinned &&
               local_box == o.local_box && world_box == o.world_box;
    }
};

// A mesh's box (family mesh), feed only: CK computes it from the vertices,
// which reCK2 does not have, when VXMESH_BOUNDINGUPTODATE is clear.
struct MeshRow {
    Box local_box;
    bool box_up_to_date = false;  // VXMESH_BOUNDINGUPTODATE

    bool operator==(const MeshRow&) const = default;
};

// A group (family grp): CKGroup's members as CK_IDs, in member order (a
// meaning: Get Nearest In Group keeps the first of equal distances).
struct GroupRow {
    std::vector<std::uint32_t> members;

    bool operator==(const GroupRow&) const = default;
};

// CKARRAYTYPE_STRING, the column type whose cells point at text.
inline constexpr std::uint32_t StringColumn = 3;

// A data array (family arr): what CKDataArray keeps that the members of this
// round read or write. A cell is the full CKUINTPTR word (4 bytes on x86, 8
// on x64), never converted; GetElement hands out its address, which stays
// while the array's shape does. A string cell's word points at the array's
// own copy of its text, 0 for none: NULL and "" differ, and == compares the
// text, not the word. So the copy, the assignment and every text write point
// the words again.
struct ArrayRow {
    std::vector<std::uint32_t> column_types;               // CK_ARRAYTYPE per column
    std::vector<std::vector<std::uintptr_t>> cells;        // per row, one word per column
    std::vector<std::vector<std::optional<std::string>>> texts;  // the shape of cells; string columns only
    std::int32_t key_column = -1;   // m_KeyColumn
    bool order = false;             // m_Order: the rows are sorted on column_index
    std::int32_t column_index = 0;  // m_ColumnIndex

    ArrayRow() = default;
    ArrayRow(const ArrayRow& o) { *this = o; }
    ArrayRow& operator=(const ArrayRow& o);
    bool operator==(const ArrayRow& o) const;  // false unless both are well formed

    // Every row has a word per column and texts of the same shape, set in
    // string columns only.
    bool well_formed() const;
    // The text of a string cell, nullopt for NULL, and the word pointing at it.
    void set_text(std::size_t row, std::size_t column, std::optional<std::string_view> text);

private:
    void point_texts();
    void point_text(std::size_t row, std::size_t column);
};

// The TT Toolbox time manager's two fields (family ttime; TT_Toolbox_RT
// TimeManager.h), one pair per VM: the manager is no CK object. The store
// owns them; the handle layer writes them into the manager before a block
// call and reads them back after. The defaults are the manager's
// constructor's (TimeManager.cpp), where CK's starts. == compares the bits.
struct TtTime {
    bool timing = true;  // m_Timing
    float time = 0.0f;   // m_Time

    bool operator==(const TtTime& o) const {
        return timing == o.timing && std::bit_cast<std::uint32_t>(time) == std::bit_cast<std::uint32_t>(o.time);
    }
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

    // CKObject::Show's write: the object flags of an existing object. False,
    // and nothing changes, for a CK_ID without one.
    bool set_object_flags(std::uint32_t id, std::uint32_t flags);

    // The entity record of `id`; nullptr without one.
    EntityRow* entity(std::uint32_t id);

    // An entity record from outside (the trace), written in place over an
    // earlier one. False, and nothing changes, for a CK_ID without an
    // existing object row.
    bool set_entity(std::uint32_t id, const EntityRow& row);

    // The mesh record of `id`; nullptr without one. Set from outside only,
    // false for a CK_ID without an existing object row.
    const MeshRow* mesh(std::uint32_t id) const;
    bool set_mesh(std::uint32_t id, const MeshRow& row);

    // The group and array records, as the entity ones: nullptr without one;
    // set from outside in place, false for a CK_ID without an existing
    // object row (and for an array that is not well formed).
    GroupRow* group(std::uint32_t id);
    bool set_group(std::uint32_t id, const GroupRow& row);
    ArrayRow* array(std::uint32_t id);
    bool set_array(std::uint32_t id, const ArrayRow& row);

    // The keyboard byte of key code `code` fed before a call (family key,
    // feed only: CKInputManager::IsKeyDown reads it); nullopt when none was.
    std::optional<std::uint8_t> key(std::uint32_t code) const;
    void set_key(std::uint32_t code, std::uint8_t state) { keys_[code] = state; }

    // The TT Toolbox time manager's fields (family ttime).
    TtTime& tt_time() { return tt_time_; }

    // Store::restore: puts back the rest of every row of a copy, in place,
    // and the copy's mesh records, key bytes and TT time (nobody keeps their
    // address). False, and nothing changes, unless the copy has the same
    // CK_IDs with the same class and name each, and entity, group and array
    // records for the same CK_IDs.
    bool restore(const World& saved);

    bool operator==(const World&) const = default;

private:
    template <class Row>
    bool set(std::map<std::uint32_t, Row>& rows, std::uint32_t id, const Row& row);

    std::map<std::uint32_t, ObjectRow> objects_;   // by CK_ID
    std::map<std::uint32_t, EntityRow> entities_;  // by CK_ID
    std::map<std::uint32_t, MeshRow> meshes_;      // by CK_ID
    std::map<std::uint32_t, GroupRow> groups_;     // by CK_ID
    std::map<std::uint32_t, ArrayRow> arrays_;     // by CK_ID
    std::map<std::uint32_t, std::uint8_t> keys_;   // by key code
    TtTime tt_time_;
};

}  // namespace reck2::state
