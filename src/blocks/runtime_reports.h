#pragma once

#include "reck2/CKBehaviorRuntime.h"

namespace reck2::blocks {

class GraphRunner;
class Shelf;

bool report_runtime(GraphRunner& runner, const Shelf& shelf, CKBehaviorReport report, CKBehaviorSink sink, void* user);

}  // namespace reck2::blocks
