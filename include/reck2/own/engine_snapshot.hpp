#pragma once

// Snapshots of everything reCK2 owns of a context: the scripts' state (snapshot.hpp) and the behavior manager's frame
// record (frame_record.hpp). The rest of the world is the host's, with what the values lead to that are addresses. Taken
// and put back between two frames. The order of a restore:
//
//   check        nothing is written if the scripts are others or were edited
//   (the host puts back which objects there are: a value outside the scripts that died since is there again under its
//   CK_ID, what came is gone. Which object is the same one is the host's to judge, by more than the CK_ID, and one it
//   takes for the same or made again gets its old lifetime: put_back takes an active object by CK_ID and lifetime)
//   put_back     for the world's handlers and `load`, which read values
//   (the parts of the world whose code calls the engine)
//   put_back     once more, last: that code may have opened ports, written values or asked for objects' next frame
//
// Values are written as bytes, never through CKParameter::SetValue, which writes the destinations too.

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "CKAll.h"
#include "reck2/own/engine.hpp"
#include "reck2/own/frame_record.hpp"
#include "reck2/own/snapshot.hpp"

namespace reck2::own {

struct EngineSnapshot {
    ScriptSnapshot scripts;
    FrameRecord frame;
    // ScriptRunner::at_rest. No state: it only saves the look at every graph.
    std::vector<program::BehaviorId> at_rest;

    std::size_t bytes() const;
};

class EngineSnapshots {
public:
    explicit EngineSnapshots(CKContext& context);
    static std::weak_ptr<const std::uint64_t> generation(CKContext& context);

    // The host gave an object it made again the number it had (its m_ID).
    void renumbered(CKObject& object);

    // Another number after every edit of the context's scripts and every entry of theirs that came, went or moved; never
    // zero. Both counters only rise, for as long as the engine lives, a ClearAll included.
    std::uint64_t version() const { return engine_.scripts.module.edits() + engine_.scripts.nodes.script_places() + 1; }
    // ... and of the values that belong to no script.
    std::uint64_t layout() const { return engine_.scripts.module.edits() + engine_.scripts.nodes.places() + 1; }

    void take(EngineSnapshot& into);
    void look_at_all() { scripts_.look_at_all(); }  // (snapshot.hpp)
    std::optional<std::string> unmarked();
    // These say what is wrong, before they write anything. The second put_back can refuse too, if the host's code in
    // between edited a script or deleted a value.
    std::optional<std::string> check(const EngineSnapshot& from);
    std::optional<std::string> put_back(const EngineSnapshot& from);
    std::optional<std::string> put_back(const EngineSnapshot& from, const FrameRecord& frame);
    std::optional<std::string> check_values(const EngineSnapshot& from, std::span<const CK_ID> creating);
    // Where two snapshots of this context part first.
    // Without `lives` an object may be another one under the same ID.
    std::optional<std::string> compare(const EngineSnapshot& a, const EngineSnapshot& b, bool lives = true) const;

    // All indirect values in the current layout, including nulls. Does not settle sleepers. Good until the next call.
    const std::vector<CKParameter*>& indirect(const EngineSnapshot* saved = nullptr);
    // Another number for another result of indirect() or other types in it; 0: nobody knows.
    std::uint64_t listed() const { return listed_; }
    static bool indirect_parent(CKParameterManager& types, const CKParameterTypeDesc* type);

    // The parameters whose value is an address, but for those that are null: what they lead to is not in the snapshot.
    std::vector<CKParameter*> addresses(const EngineSnapshot& of) const;

private:
    CKContext& ck_;
    Engine& engine_;
    ScriptSnapshots scripts_;
    std::vector<CKParameter*> indirect_;
    std::uint64_t listed_ = 0;  // the layout they are of; 0: of another one
};

}  // namespace reck2::own
