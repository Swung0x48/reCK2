#pragma once

// The scripts' state, loose: every node's record (record.hpp) and every parameter's value (value.hpp) in an allocation
// of its own, found by the entry of the program module it belongs to. Everybody who runs or edits scripts works on this
// one copy: the classes (sdk/ck) hold addresses into it, the store of the reference interpreter (state/store.hpp) too.
//
// An entry has its state from add() until it is freed. A port's word lies in the record of the behaviour that lists the
// port, a link's countdown in that of its graph; one that no list names has a place of its own. A record has the size
// its lists give, so an edit of a list makes another record: level() moves the words and says whose place changed.
// A port or a link lies in one list; found in two, the list levelled last has it.

#include <cstdint>
#include <memory>
#include <vector>

#include "reck2/own/record.hpp"
#include "reck2/own/value.hpp"
#include "reck2/program/program.hpp"
#include "reck2/program/stable.hpp"

namespace reck2::own {

class Nodes {
public:
    Nodes() = default;
    Nodes(const Nodes& o);  // the state, in places of its own
    Nodes& operator=(const Nodes&) = delete;

    // The state of an entry; nullptr without one (an empty or stale handle).
    NodeRecord* node(program::BehaviorId id) const {
        const Slot* s = find(id, program::Kind::Behavior);
        return s ? static_cast<Node*>(s->at)->record() : nullptr;
    }
    std::uint32_t* port(program::IoId id) const { return at<std::uint32_t>(id, program::Kind::Io); }
    Countdown* countdown(program::LinkId id) const { return at<Countdown>(id, program::Kind::Link); }
    ParamValue* value(program::ParamId id) const { return at<ParamValue>(id, program::Kind::Param); }
    // An input parameter has no value; its state is the bits of its flag word.
    std::uint32_t* bits(program::ParamInId id) const { return at<std::uint32_t>(id, program::Kind::ParamIn); }

    // Whether no list has the port.
    bool alone(program::IoId id) const {
        const Slot* s = find(id, program::Kind::Io);
        return s && s->alone;
    }

    bool has(program::Ref id) const { return id.index < slots_.size() && slots_[id.index].generation == id.generation; }

    // The initial state of a new entry: nothing runs, a countdown of 1, an empty value.
    void add(const program::Module& m, program::Ref entry);
    // Ends the state of an entry that goes. `moved`, here and in level, gets the entries whose state lies elsewhere now.
    void remove(program::Ref entry, std::vector<program::Ref>& moved) {
        if (has(entry))
            drop(slots_[entry.index], &moved);
    }
    // After an edit of the lists of `b`.
    void level(const program::Module& m, program::BehaviorId b, std::vector<program::Ref>& moved);
    // After any edits: every entry, the freed ones included. The new entries.
    std::vector<program::Ref> level(const program::Module& m);

private:
    struct Node {
        std::unique_ptr<std::uint32_t[]> memory;
        std::vector<program::IoId> ports;  // inputs, then outputs, as they lie in the record
        std::vector<program::LinkId> links;

        NodeRecord* record() const { return reinterpret_cast<NodeRecord*>(memory.get()); }
        std::uint32_t* port(std::size_t i) const { return record()->inputs() + i; }
        Countdown* countdown(std::size_t i) const { return record()->countdowns() + i; }
        bool holds(const void* at) const;
        bool lists(const program::Behavior& b) const;  // what `b` lists
    };

    // One entry number. Generation 0: it has no state.
    struct Slot {
        program::Kind kind = program::Kind::Prototype;
        std::uint32_t generation = 0;
        void* at = nullptr;
        bool alone = false;  // a port or a link in no record
    };

    const Slot* find(program::Ref id, program::Kind kind) const {
        if (id.index >= slots_.size())
            return nullptr;
        const Slot& s = slots_[id.index];
        return s.generation == id.generation && s.kind == kind ? &s : nullptr;
    }
    Slot* find(program::Ref id, program::Kind kind) {
        return const_cast<Slot*>(static_cast<const Nodes*>(this)->find(id, kind));
    }
    template <typename T>
    T* at(program::Ref id, program::Kind kind) const {
        const Slot* s = find(id, kind);
        return s ? static_cast<T*>(s->at) : nullptr;
    }

    static Node make(const program::Behavior& b);
    void put(Slot& s, void* place);  // moves a port's or a link's state; nullptr: a place of its own
    void leave(const Node& node, std::vector<program::Ref>* moved);
    void drop(Slot& s, std::vector<program::Ref>* moved = nullptr);

    std::vector<Slot> slots_;  // by entry number
    program::Pool<Node> nodes_;
    program::Pool<std::uint32_t> words_;  // of ports alone, and the bits of input parameters
    program::Pool<Countdown> countdowns_;
    program::Pool<ParamValue> values_;
};

// The program and its scripts' state.
struct Scripts {
    program::Module module;
    Nodes nodes;
};

}  // namespace reck2::own
