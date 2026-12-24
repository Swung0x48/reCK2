#pragma once

// What the behaviour manager keeps from one frame to the next: which objects are active, in which order, and what was
// asked for the next frame. A snapshot carries it beside the scripts' state. The lists themselves are the manager's
// public fields, in the types of the CK API, because hosts read and write them.
//
// The scripts of the active objects run in the order of `objects`. The table is applied in the order of its buckets,
// which depends on all that was ever put in: the same entries put into another table can come out in another order. So a
// record has the table as it lies, by a copy, never its entries alone.

#include <vector>

#include "CKBehaviorManager.h"

namespace reck2::own {

struct FrameRecord {
    // With their lifetimes, since a CK_ID goes to another object after a deletion. A host that made an object again gives
    // it its old lifetime first (engine_snapshot.hpp).
    std::vector<CKObjectHandle> objects;
    BeObjectTable next_frame;
};

FrameRecord frame_record(const CKBehaviorManager& manager);
// Whether the active objects of the record are all there, by CK_ID and lifetime.
bool fits(const CKBehaviorManager& manager, const FrameRecord& record);
// False, and nothing changes, when it does not fit.
bool put_back(CKBehaviorManager& manager, const FrameRecord& record);

}  // namespace reck2::own
