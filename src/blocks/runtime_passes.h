#pragma once

#include <deque>

#include "reck2/CKBehaviorRuntime.h"
#include "reck2/blocks/changes.hpp"

namespace reck2::blocks {

// The runner borrows the names in its table for the life of this configuration.
class RuntimePasses {
public:
    std::string read(const CKBehaviorOptions& options);
    Changes changes;

private:
    const char* copy(CKSTRING name);
    std::deque<std::string> names_;
};

}  // namespace reck2::blocks
