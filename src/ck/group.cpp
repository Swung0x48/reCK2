// The group handle (docs/spec/graph-bytecode.md 8.6, "group";
// docs/impl/n2-world.md W5): the members of CKGroup the listed blocks call
// (Get Nearest In Group, TT Extra's hit frames), on the world area's group
// record. Every CKGroup of reCK2 is a GroupHandle (handles.hpp), so these
// definitions of the header class's own members read the record by m_ID.
// The rules are CK2's CKGroup.cpp (function names below).

#include <cstddef>
#include <cstdint>
#include <vector>

#include "CKAll.h"
#include "handles.hpp"
#include "reck2/ck/context.hpp"

namespace {

const std::vector<std::uint32_t>& members_of(CKContext* context, CK_ID id) {
    if (const reck2::state::GroupRow* row = reck2::ck::world_of(context).group(id))
        return row->members;
    reck2::ck::no_record(id, "group");
}

}  // namespace

CK_CLASSID CKGroup::m_ClassID = CKCID_GROUP;

// CKGroup.cpp's constructor, without the global group index it takes from the
// object manager (for the group bits IsInGroup reads, fatal this round). The
// members are in the world area: m_ObjectArray stays empty.
CKGroup::CKGroup(CKContext* Context, CKSTRING Name)
    : CKBeObject(Context, Name), m_CommonClassId(CKCID_BEOBJECT), m_ClassIdUpdated(FALSE), m_GroupIndex(0) {}

CKGroup::~CKGroup() = default;

CK_CLASSID CKGroup::GetClassID() {
    return m_ClassID;
}

int CKGroup::GetObjectCount() {
    return static_cast<int>(members_of(m_Context, m_ID).size());
}

// CKGroup.cpp GetObject: NULL out of range, else the member in member order,
// here its world handle. A member known absent gives NULL; CK holds no such
// member (CheckPreDeletion removes it, shifting the later ones), so a record
// with one answers as CK only for callers that skip NULL and do not index
// (graph-bytecode.md 8.6).
CKBeObject* CKGroup::GetObject(int pos) {
    const std::vector<std::uint32_t>& members = members_of(m_Context, m_ID);
    if (pos < 0 || static_cast<std::size_t>(pos) >= members.size())
        return nullptr;
    return reck2::ck::context_of(*m_Context).world_object(members[static_cast<std::size_t>(pos)]);
}
