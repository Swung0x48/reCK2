#pragma once

// What a CKBeObject has in its world's memory (by_id.hpp).

#include <cstdint>

namespace reck2::state {

struct ObjectState {
    std::int32_t waiting;  // how often it was said that it waits for messages
    std::int32_t priority;
    float last_execution_time;
};

}  // namespace reck2::state
