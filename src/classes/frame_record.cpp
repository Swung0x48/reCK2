#include "reck2/own/frame_record.hpp"

#include <algorithm>

#include "CKAll.h"

namespace reck2::own {

FrameRecord frame_record(const CKBehaviorManager& manager) {
    FrameRecord record;
    for (CKObject* const object : manager.m_BeObjects)
        record.objects.push_back(manager.m_Context->GetObjectHandle(object->GetID()));
    record.next_frame = manager.m_BeObjectNextFrame;
    return record;
}

bool fits(const CKBehaviorManager& manager, const FrameRecord& record) {
    return std::ranges::all_of(record.objects, [&](const CKObjectHandle& object) {
        return manager.m_Context->GetObjectByHandle(object) != nullptr;
    });
}

bool put_back(CKBehaviorManager& manager, const FrameRecord& record) {
    if (!fits(manager, record))
        return false;
    XObjectPointerArray objects;
    for (const CKObjectHandle& object : record.objects)
        objects.PushBack(manager.m_Context->GetObjectByHandle(object));
    manager.m_BeObjects = objects;
    manager.m_BeObjectNextFrame = record.next_frame;
    return true;
}

}  // namespace reck2::own
