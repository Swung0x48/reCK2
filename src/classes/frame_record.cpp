#include "reck2/own/frame_record.hpp"

#include "CKAll.h"

namespace reck2::own {

FrameRecord frame_record(const CKBehaviorManager& manager) {
    FrameRecord record;
    for (CKObject* const object : manager.m_BeObjects)
        record.objects.push_back(object->GetID());
    record.next_frame = manager.m_BeObjectNextFrame;
    return record;
}

bool put_back(CKBehaviorManager& manager, const FrameRecord& record) {
    XObjectPointerArray objects;
    for (const CK_ID id : record.objects) {
        CKObject* const object = manager.m_Context->GetObject(id);
        if (!object)
            return false;
        objects.PushBack(object);
    }
    manager.m_BeObjects = objects;
    manager.m_BeObjectNextFrame = record.next_frame;
    return true;
}

}  // namespace reck2::own
