// The physics' state as a section of CK2's CKRuntimeSnapshot: BallanceMMO's savestate blob, taken and put back by its own
// functions (BallanceMMOCommon/include/physics/physics_savestate.hpp), which any program has that builds physics_RT from
// source.
//
// The blob goes to another process, so both ways are those of BallanceMMO's travelling blob: the address of the
// environment is cleared, bodies of the same name are told apart by their order, and the calls that wait for the next
// step (PreSimulate) are neither compared nor put back. The bodies and their surfaces are there before a restore, so this
// section comes after the scripts and the world. A restore is strict: the first body or contact without its like is a
// reason to refuse, and the context is thrown away then (CKRuntimeSnapshot.h).
#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "CKRuntimeSnapshot.h"
#include "physics/physics_savestate.hpp"

namespace snapshot {

class PhysicsSection {
public:
    explicit PhysicsSection(CKIpionManager &physics) : physics_(physics) {}

    // For CKRuntimeSnapshot, as long as this object lives.
    CKSnapshotSection section() {
        return {CKGUID(0x424d4d4f, 0x49565053), 1, this,
                [](void *self, XArray<CKBYTE> &out) { return static_cast<PhysicsSection *>(self)->capture(out); },
                [](void *self, const CKBYTE *bytes, int size) {
                    return bmmo::physics::check_savestate(bytes, static_cast<std::size_t>(size),
                                                          static_cast<PhysicsSection *>(self)->refused_);
                },
                [](void *self, const CKBYTE *bytes, int size) {
                    return bmmo::physics::set_savestate(&static_cast<PhysicsSection *>(self)->physics_, bytes,
                                                        static_cast<std::size_t>(size), bmmo::physics::SAVESTATE_STRICT,
                                                        static_cast<PhysicsSection *>(self)->refused_, nullptr, {});
                }};
    }
    // Why the last capture, check or restore said no.
    const std::string &refused() const { return refused_; }

private:
    bool capture(XArray<CKBYTE> &out) {
        std::vector<std::uint8_t> blob;
        if (!bmmo::physics::get_savestate(&physics_, blob, refused_))
            return false;
        bmmo::physics::clear_environment_identity(blob);
        out.Resize(static_cast<int>(blob.size()));
        std::copy(blob.begin(), blob.end(), out.Begin());
        return true;
    }

    CKIpionManager &physics_;
    std::string refused_;
};

}  // namespace snapshot
