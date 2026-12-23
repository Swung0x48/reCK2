#pragma once

// The view the physics blocks need besides view.hpp's.

#include "PhysicsCallback.h"

#include "reck2/blocks/view.hpp"

namespace reck2::blocks::view {

class PhysicsCallback : public ::PhysicsCallback {
public:
    using ::PhysicsCallback::PhysicsCallback;
    CKBehavior* GetBehavior() const { return static_cast<CKBehavior*>(::PhysicsCallback::GetBehavior()); }
};

}  // namespace reck2::blocks::view
