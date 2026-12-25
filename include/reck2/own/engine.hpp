#pragma once

// What reCK2 keeps for one context, behind its behaviour manager (sdk/ck/CKBehaviorManager.h): the program, the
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
// All objects of a context are gone before its behaviour manager is.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "reck2/own/nodes.hpp"
#include "reck2/own/runner.hpp"
#include "reck2/program/program.hpp"

class CKObject;

namespace reck2::lean::native {
struct Library;
}

namespace reck2::own {

struct Engine final : Follower {
    Engine() { scripts.nodes.follow(*this); }
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    Scripts scripts;

    // While a file is loaded: the values of its parameters lie together.
    std::optional<Nodes::FileValues> file;

    // Who runs the scripts (runner.hpp); its owner installs it here, before the first frame. nullptr: nobody.
    ScriptRunner* runner = nullptr;
    // For the members of the classes, before they write the scheduler's state of `b`.
    void touched(program::BehaviorId b) const {
        if (runner)
            runner->touched(b);
    }

    // What plugins with printed scripts have handed this context (CKBehaviorManager::TakeScripts), taken or not: that is
    // for whoever looks scripts up in them (blocks/shelf.hpp). They stay loaded as long as the context lives.
    struct Handed {
        const lean::native::Library* library;
        std::string file;  // as the plugin manager has it
    };
    std::vector<Handed> libraries;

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
};

}  // namespace reck2::own
