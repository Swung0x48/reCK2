#pragma once

// What reCK2 keeps for one context, behind its behavior manager (sdk/ck/CKBehaviorManager.h): the program, the
// scripts' state, and the table that finds the object of an entry.
//
// The classes (sdk/ck, src/classes) and the module are two sides of one program. An object is made with its entry and
// the entry goes with its object; a member that edits does it with the module's edits (program/edit.hpp), which say
// whose structure changed. An object that is gone leaves stale handles behind, which find nothing: a member gives NULL
// where CK2 would follow a dangling pointer.
//
// The objects themselves are the world's: it makes and frees them, gives their CK_IDs and holds their names and flag
// words (CKObject). So the name in the module is only the one its entry was made with.
//
// All objects of a context are gone before its behavior manager is.

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "reck2/own/nodes.hpp"
#include "reck2/own/runner.hpp"
#include "reck2/own/sleepers.hpp"
#include "reck2/program/program.hpp"
#include "reck2/state/by_id.hpp"
#include "reck2/state/object_state.hpp"

class CKObject;

namespace reck2::own {

// A bit for each CK_ID.
struct IdSet {
    std::vector<std::uint64_t> words;
    void set(std::uint32_t id) {
        if (id / 64 >= words.size())
            words.resize(2 * (id / 64 + 1));
        words[id / 64] |= std::uint64_t{1} << id % 64;
    }
    bool has(std::uint32_t id) const { return id / 64 < words.size() && words[id / 64] >> id % 64 & 1; }
    void clear() { words.assign(words.size(), 0); }
};

struct Engine final : Follower {
    Engine() { scripts.nodes.follow(*this); }
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    Scripts scripts;

    // The current runner can also belong to the host or a tool.
    ScriptRunner* runner = nullptr;
    // Which of them the script phase goes past.
    Sleepers sleepers{*this};
    // For the members of the classes, before they write the scheduler's state of `b`; empty: that of all.
    void touched(program::BehaviorId b) {
        if (b)
            sleepers.wake(b);
        else
            sleepers.order_changed();
        if (runner)
            runner->touched(b);
    }

    // The object of an entry; nullptr for an empty or stale handle, and for an entry that has none yet.
    CKObject* object(program::Ref entry) const {
        if (entry.index >= objects_.size())
            return nullptr;
        const Slot& s = objects_[entry.index];
        return s.generation == entry.generation ? s.object : nullptr;
    }

    // An entry made before its object, by an edit or a decoder: the next object of its kind stands for it.
    void adopt(program::Ref entry) { waiting_ = entry; }

    // For the constructors and destructors. The entry adopt() named, if it is of this kind.
    program::Ref take(program::Kind kind);
    // The object of an entry from now on. True: the entry had no state, and has its initial one now.
    bool hold(program::Ref entry, CKObject& object);
    // The entry and its state go, if `object` is still the entry's.
    void release(program::Ref entry, const CKObject& object);

    // After an edit of the ports or links of `b`: the record fits them again, and its objects know where it lies.
    void level(program::BehaviorId b) { scripts.nodes.level(scripts.module, b); }
    void moved(std::span<const program::Ref> entries) override;
    // After edits that did not come through the classes: every object knows where its entry and state lie, and its
    // type.
    void refresh();

    // Functions that are no prototype's have a number in the module (program::Kernel::host). They start here; smaller
    // ones are the host's.
    static constexpr std::uint32_t FirstFunction = 0x80000000;
    using Function = void (*)();
    std::uint32_t number(Function function);
    Function function(std::uint32_t number) const {
        const std::uint32_t i = number - FirstFunction;
        return i < functions_.size() ? functions_[i] : nullptr;
    }
    std::uint32_t function_count() const { return static_cast<std::uint32_t>(functions_.size()); }

private:
    struct Slot {
        std::uint32_t generation = 0;
        CKObject* object = nullptr;
    };

    std::vector<Slot> objects_;  // by entry number
    program::Ref waiting_;
    std::vector<Function> functions_;

public:
    // Observers that outlive ClearAll can distinguish even two empty worlds.
    std::shared_ptr<std::uint64_t> generation;

    // Counts what decides who the objects are, and no script's edit: births and deaths, names, which are dynamic, their
    // application data, attributes and scripts. CK tells of it (CKObjectsChanged, sdk/patches/0129).
    std::uint64_t objects_changed = 0;
    // The objects that were meant, since a snapshot last looked, and how often one did.
    IdSet objects_altered;
    std::uint64_t altered_taken = 0;
    // The same for what a snapshot is refused for once it is another than then (sdk/patches/0131).
    std::uint64_t attributes_changed = 0, scripts_changed = 0, message_names_changed = 0, columns_changed = 0;
    // ... and for what it takes anew and puts back then.
    std::uint64_t scenes_changed = 0, groups_changed = 0;
    std::uint64_t arrays_reshaped = 0;  // CKBehaviorManager::ArrayReshaped

    // State of the world that is no script's (CKWorldMemory, sdk/patches/0132), and how often a snapshot took the marks of
    // what was written there.
    state::Heap world{state::Area::Changing};
    state::ById<state::ObjectState> object_states{world};
    std::uint64_t world_taken = 0;

    // The addresses blocks have on loan just now, where they are counted (CKLend::Count).
    int lent = 0;

    // Which flag words of objects were written since a snapshot last looked, and which IDs went to another object
    // (CKObjectFlagsWritten, sdk/patches/0130). And how often a snapshot did.
    IdSet flags_written;
    std::uint64_t flags_taken = 0;

    // Keep the optional owner out of the frame data and destroy it first.
    std::unique_ptr<ScriptRunner> interpreter;
};

}  // namespace reck2::own
