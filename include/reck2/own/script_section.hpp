#pragma once

// The scripts' state (script_state.hpp) with the behaviour manager's lists for the next frame, as a section of CK2's
// CKRuntimeSnapshot: the module that owns the script classes writes and reads its own part.
//
// After the loose entries the bytes go on:
//
//   active       a count, then the names of the active objects in their order (CKBehaviorManager::m_BeObjects)
//   next frame   the table's buckets | a count, then a name and what was asked, in the order the table is applied in
//
// All objects are there before a restore, with their types and what their values hold that is an address. `addresses` can
// make the latter: the check calls it when all other values are in their places already.

#include <functional>
#include <optional>
#include <string>

#include "CKRuntimeSnapshot.h"
#include "reck2/own/game_folder.hpp"
#include "reck2/own/script_state.hpp"

namespace reck2::own {

inline const CKGUID ScriptSectionGuid(0x52434b32, 0x53435053);
inline constexpr CKDWORD ScriptSectionVersion = 1;

class ScriptSection {
public:
    // `needs`: what the host declared, in its own words (host_needs::text). Bytes made for others are refused.
    // `addresses` says why not, or nothing. A check that has it changes the context, also when it refuses.
    using Addresses = std::function<std::string()>;
    ScriptSection(CKContext& context, std::string needs, GameFolder folder = {}, Addresses addresses = nullptr)
        : ck_(context), needs_(std::move(needs)), folder_(std::move(folder)), addresses_(std::move(addresses)) {}

    // For CKRuntimeSnapshot, as long as this object lives.
    CKSnapshotSection section();
    // Why the last check or restore said no.
    const std::string& refused() const { return refused_; }

private:
    void capture(XArray<CKBYTE>& out);
    bool check(const CKBYTE* bytes, int size);
    bool read(const CKBYTE* bytes, int size, Pass pass);

    CKContext& ck_;
    std::string needs_;
    GameFolder folder_;
    Addresses addresses_;
    std::optional<StateOutline> outline_;  // of the scripts the last pass met: a restore reads its bytes three times
    std::string refused_;
};

}  // namespace reck2::own
