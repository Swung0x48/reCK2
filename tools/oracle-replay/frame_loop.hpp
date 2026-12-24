#pragma once

// The behaviour manager that drives the frames of a trace (frames.cpp): the script classes' own, CKBehaviorManager, in a
// build with the CK layer (real_kernels_ck.cpp), the VM's (interp::BehaviorManager) without it. The world's part, what
// the lines of the trace say of the objects, goes in; the manager decides, and the replay follows it.
//
// Objects are world objects by CK_ID.

#include <cstdint>
#include <utility>
#include <vector>

#include "reck2/program/ids.hpp"

namespace reck2::oracle {

class FrameLoop {
public:
    using Objects = std::vector<std::uint32_t>;
    using Scripts = std::vector<program::BehaviorId>;
    using NextFrame = std::vector<std::pair<std::uint32_t, std::int32_t>>;  // in the table's order: CK_ID, net count

    // Told by execute(), in the course of a pass.
    class Follower {
    public:
        // After the activation pass, before the first script: what the pass acted on, in its order.
        virtual void activated(const Scripts& scripts) = 0;
        // Runs a script; the manager goes on when it returns.
        virtual void run(program::BehaviorId script) = 0;

    protected:
        ~Follower() = default;
    };

    virtual ~FrameLoop() = default;

    // The active objects as the world has them, unsorted; an object's priority and scripts. known: either was said of it.
    virtual void set_objects(const Objects& ids) = 0;
    virtual Objects objects() const = 0;
    virtual bool known(std::uint32_t id) const = 0;
    virtual void set_priority(std::uint32_t id, std::int32_t priority) = 0;
    virtual std::int32_t priority(std::uint32_t id) const = 0;
    virtual void set_scripts(std::uint32_t id, const Scripts& scripts) = 0;
    virtual Scripts scripts(std::uint32_t id) const = 0;

    virtual void add_object_next_frame(std::uint32_t id) = 0;
    virtual void remove_object_next_frame(std::uint32_t id) = 0;
    virtual NextFrame next_frame() const = 0;

    // CKBehavior::Activate, and what CKScene::ActivateScript asks for the next pass.
    virtual void activate(program::BehaviorId behavior, bool active, bool reset) = 0;
    virtual void request(program::BehaviorId script, bool active, bool reset) = 0;

    // CKBehaviorManager::PreProcess and Execute.
    virtual void begin_frame() = 0;
    virtual void execute(float delta, Follower& follower) = 0;
};

}  // namespace reck2::oracle
