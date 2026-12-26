// The script half of CK2's CKRuntimeSnapshot (CKSnapshotCodec.h there) for these classes. Their state is not in the walk
// over the objects: it is a section (own/script_section.hpp), without which there is no snapshot.

#include "CKAll.h"
#include "CKSnapshotCodec.h"
#include "access.hpp"
#include "reck2/own/script_section.hpp"

const CKDWORD CKSnapshotCodec::Format = 0x32524B43;  // "CKR2"

bool CKSnapshotCodec::Script(CKObject* object) {
    return static_cast<bool>(reck2::own::Access::entry(object));
}

void CKSnapshotCodec::Schedule() {
    CKBehaviorManager& manager = *ctx->GetBehaviorManager();
    if (manager.m_CurrentBehavior)
        return Fail(CK_SNAPSHOT_BUSY);
    bool scripts = false;
    for (int i = 0; i < sectionCount; ++i)
        scripts = scripts || sections[i].guid == reck2::own::ScriptSectionGuid;
    if (!scripts)
        return Fail(CK_SNAPSHOT_UNSUPPORTED);
    Field(manager.m_BehaviorMaxIteration);
}
