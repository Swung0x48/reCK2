#pragma once

// The scripts' state: every node's record (record.hpp) and every parameter's value (value.hpp), found by the entry of
// the program module it belongs to. Everybody who runs or edits scripts works on this one copy: the classes (sdk/ck)
// hold addresses into it, the store of the reference interpreter (state/store.hpp) and compiled code (own_host.hpp) too.
//
// An entry has its state from add() until it is freed. A port's word lies in the record of the behavior that lists the
// port, a link's countdown in that of its graph; one that no list names has a place of its own. A record has the size
// its lists give, so an edit of a list makes another record: level() moves the words and says whose place changed.
// A port or a link lies in one list; found in two, the list leveled last has it. The place of a child's RunBits is its
// number in the graph's list: a list is leveled after every edit, before a script runs. Of two lists that name a child
// the one of its parent has it, else the one that had it first; the other graph runs without a body (OwnHost::has_children).
//
// A record is loose at first, in a block of its own. pack() puts those of one script side by side into its block. A value is
// somewhere else and stays there, whatever happens to its script (value.hpp).
//
// The state lies in heaps of the world's memory (state/memory.hpp): the records with the words of ports, links and input
// parameters, the values, the strings, and what says of every value where it is. Copies of these heaps are what a snapshot
// has (snapshot.hpp). Everything else here is no state: which entries there are, and where the state of each lies.
//
// Where a record, a port's word or a countdown lies now is in one small object per entry (Node, Port, Arc), which stays
// where it is as long as the entry lives. Whoever follows those need not hear of moves; whoever keeps the address itself
// is told (Follower).
//
// State is const for everybody. Whoever writes goes through the door (state/mark.hpp), and so do the members here that
// write. What a block can reach that runs code of its own is marked before the call: reach(). So are all records of a script
// before its printed or stitched code runs (PrintedScript::run).

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "reck2/own/record.hpp"
#include "reck2/own/value.hpp"
#include "reck2/program/program.hpp"
#include "reck2/program/stable.hpp"
#include "reck2/state/memory.hpp"

namespace reck2::own {

// Derived from the live record. Only multiword lists need an index. Never packed or saved.
struct NodeIndex {
    SparseSet active, waiting;  // nonempty mask words
    SparseSet inputs, outputs;  // open ports
    SparseSet delayed;          // link positions in the graph, including orphan waits
    bool tracks_delays = false;
};

// The block records lie in: that of one loose record, or that of a whole script. Whatever lies in it holds it, so it goes
// with the last record that leaves it, by an edit, a new block or its end.
using Block = std::shared_ptr<const std::byte[]>;

// What a block of code can write without a word to anybody: the values of its parameters, those it reads and the
// destinations included.
struct Reach {
    std::uint64_t edits = UINT64_MAX, places = 0;  // Module::edits and Nodes::script_places when it was found
    std::uint64_t marked = 0;                      // Nodes::cleared when it was marked last
    std::vector<const ParamValue*> values;
};

// The state of a behavior.
struct Node {
    const NodeRecord* record = nullptr;  // never null; of one that is gone: nobody's
    RunBits bits;                        // in the masks of `graph`; without one in the node's own flags
    const ChildMasks* masks = nullptr;   // of a graph: those of the record
    program::BehaviorId id;              // empty: gone
    // Of a graph that generic code runs: what is still to do, the top last.
    std::vector<program::BehaviorId> stack;

    Block memory;                      // where the record lies
    std::vector<program::IoId> ports;  // inputs, then outputs, as they lie in the record
    std::vector<program::LinkId> links;
    std::vector<program::BehaviorId> children;  // by their numbers in the masks
    Node* graph = nullptr;
    std::unique_ptr<NodeIndex> index;
    std::unique_ptr<Reach> reach;

    void rebuild_index();
    void port_changed(std::uint32_t place, bool on) const;
    void track_delays();
    template <class F>
    void active_words(const F& f, bool reverse = false) const {
        if (record->shape.masks > 1)
            index->active.each(f, reverse);
        else if (record->shape.masks && masks->active)
            f(0u);
    }
    template <class F>
    void each_delay(const F& f) const {
        if (index && index->tracks_delays)
            index->delayed.each(f);
        else
            for (std::uint32_t i = 0; i < record->shape.links; ++i)
                if (countdown(i)->waiting)
                    f(i);
    }

    void lies_at(const NodeRecord* at) {
        record = at;
        masks = at->masks();
        if (!graph)
            bits = RunBits{{&at->flags, program::behavior_flags::Active}, {&at->flags, program::behavior_flags::WaitsForMessage}};
    }
    // All that behavior_flags::StateMask names.
    std::uint32_t flags() const { return static_cast<std::uint32_t>(record->flags) | bits.flags(); }
    void add_flags(std::uint32_t flags) {
        state::write(&record->flags, record->flags | (flags & ~RunBits::Flags));
        bits.set(flags, true);
    }
    void drop_flags(std::uint32_t flags) {
        state::write(&record->flags, record->flags & ~std::uint64_t{flags & ~RunBits::Flags});
        bits.set(flags, false);
    }

    const std::uint32_t* port(std::size_t i) const { return record->inputs() + i; }
    const std::uint32_t* output(std::size_t i) const { return port(record->shape.inputs + i); }
    const Countdown* countdown(std::size_t i) const { return record->countdowns() + i; }
    // Which word of the record; NoIndex: it lies elsewhere.
    std::uint32_t place(const std::uint32_t* port) const;
    std::uint32_t place(const Countdown* countdown) const;
};

struct Port {
    const std::uint32_t* word = nullptr;
    program::IoId id;
    bool alone = false;  // in no record
    Node* wide = nullptr;  // only for a list of more than one word of ports

    void write(std::uint32_t flags) {
        state::write(word, flags);
        if (wide)
            wide->port_changed(wide->place(word), flags != 0);
    }
    void set(bool on) { write(on ? PortActive : 0); }
};

struct Arc {
    const Countdown* down = nullptr;
    program::LinkId id;
    bool alone = false;
    Node* graph = nullptr;

    void set_left(std::int16_t left) { state::write(down, {left, down->waiting}); }
    void wait(bool on) {
        state::write(down, {down->left, static_cast<std::uint16_t>(on)});
        if (graph && graph->index && graph->index->tracks_delays)
            graph->index->delayed.set(graph->place(down), on);
    }
};

// Keeps addresses of records, port words, countdowns or values.
class Follower {
public:
    // The state of these entries lies elsewhere now.
    virtual void moved(std::span<const program::Ref> entries) = 0;

protected:
    ~Follower() = default;
};

class Nodes {
public:
    Nodes();
    Nodes(const Nodes& o);  // the state, in places of its own, every record loose
    Nodes& operator=(const Nodes&) = delete;

    void follow(Follower& follower) { followers_.push_back(&follower); }
    void unfollow(Follower& follower) { std::erase(followers_, &follower); }

    // The state of an entry; nullptr without one (an empty or stale handle).
    const Node* find(program::BehaviorId id) const { return at<Node>(id, program::Kind::Behavior); }
    const Port* find(program::IoId id) const { return at<Port>(id, program::Kind::Io); }
    const Arc* find(program::LinkId id) const { return at<Arc>(id, program::Kind::Link); }
    // ... and where it lies now.
    const NodeRecord* node(program::BehaviorId id) const {
        const Node* const n = find(id);
        return n ? n->record : nullptr;
    }
    const std::uint32_t* port(program::IoId id) const {
        const Port* const p = find(id);
        return p ? p->word : nullptr;
    }
    const Countdown* countdown(program::LinkId id) const {
        const Arc* const a = find(id);
        return a ? a->down : nullptr;
    }
    // The same for who changes it. They stay where they are while the entry lives.
    Node* kept(program::BehaviorId id) const { return at<Node>(id, program::Kind::Behavior); }
    Port* kept(program::IoId id) const { return at<Port>(id, program::Kind::Io); }
    Arc* kept(program::LinkId id) const { return at<Arc>(id, program::Kind::Link); }
    // Where this lies, only settle() and place() change.
    const ParamValue* value(program::ParamId id) const { return saved_at<ParamValue>(id, program::Kind::Param); }
    // An input parameter has no value; its state is the bits of its flag word.
    const std::uint32_t* bits(program::ParamInId id) const { return saved_at<std::uint32_t>(id, program::Kind::ParamIn); }

    // Before code of its own runs for a block: marks what it can write. Once is enough until the marks are taken away.
    void reach(const program::Module& m, Node& block) {
        if (cleared_ != 0 && !(block.reach && block.reach->marked == cleared_)) [[unlikely]]
            mark_reach(m, block);
    }
    // For tests: no more such marks. They would hide a write that forgot its own.
    void leave_out_reach() { no_reach_ = true; }
    // For copies: the marks were taken away. Gives the number of this time; as long as cleared() is that, nobody else has
    // taken them. 0: nobody ever has, and a world without snapshots pays nothing for reach().
    std::uint64_t clear() { return ++cleared_; }
    std::uint64_t cleared() const { return cleared_; }

    // What compiled code and the sleepers know of a value, which is no state of the world's. owed: a countdown of a script
    // that sleeps, it is behind (sleepers.hpp). wired: some block's code has read it by address, it is never owed.
    bool owed(program::ParamId id) const { return slots_[id.index].owed; }
    void owe(program::ParamId id, bool on) { slots_[id.index].owed = on; }
    bool wired(program::ParamId id) const { return slots_[id.index].wired; }
    void wire(program::ParamId id) { slots_[id.index].wired = true; }

    // Whether no list has the port or the link.
    template <typename T>
    bool alone(T id) const {
        const auto* const p = find(id);
        return p && p->alone;
    }

    // Calls f(program::ParamId) for every value there is, by entry number.
    template <typename F>
    void each_value(const F& f) const {
        for (std::uint32_t i = 0; i < slots_.size(); ++i)
            if (slots_[i].generation && slots_[i].kind == program::Kind::Param)
                f(program::ParamId{i, slots_[i].generation});
    }

    // What stands for a node that is gone: whoever still writes its state writes here.
    Node nobody() {
        Node node;
        node.lies_at(init_record(others_.add(sizeof(NodeRecord)), {}));
        return node;
    }

    bool has(program::Ref id) const { return id.index < slots_.size() && slots_[id.index].generation == id.generation; }

    // The initial state of a new entry: nothing runs, a countdown of 1, an empty value.
    void add(const program::Module& m, program::Ref entry);
    // Ends the state of an entry that goes. `loose`: a value that belongs to no script.
    void remove(program::Ref entry, bool loose = false);
    // After an edit of the lists of `b`.
    void level(const program::Module& m, program::BehaviorId b);
    // After any edits: every entry, the freed ones included. The new entries.
    std::vector<program::Ref> level(const program::Module& m);

    void rebuild_indexes();  // after a bulk restore

    // Another number whenever an entry came or went, or a record, a port's word, a countdown or a value of a fixed size
    // lies elsewhere.
    std::uint64_t places() const { return places_; }
    // ... but for a value that came, or one that belonged to no script and went. One that comes to a script edits it.
    std::uint64_t script_places() const { return places_ - loose_; }

    // The values that came, went or lie elsewhere since value_changes() was `since`, some more than once; nothing: too many.
    std::uint64_t value_changes() const { return forgotten_ + changed_values_.size(); }
    std::optional<std::span<const program::ParamId>> value_changes(std::uint64_t since) const;

    // What the type of a value says of it, and so where it lies (value.hpp). For whoever knows the types.
    void settle(program::ParamId id, ValueKind kind);
    // The value of an entry that was made anew is the one that lies there, after a copy was put back.
    void place(program::ParamId id, const ParamValue& value);
    // A copy was put back: these values have other bytes or another size now, as far as anybody is here to know them.
    void moved(std::span<const program::ParamId> values) {
        moved_.insert(moved_.end(), values.begin(), values.end());
        tell();
    }
    // A value that belongs to no script has another type of the same kind.
    void retyped(program::ParamId id) {
        ++places_, ++loose_;
        value_changed(id);
    }
    // Another size gives the value new bytes, all zero, in another place, and says so; the same size keeps them.
    void resize(program::ParamId id, std::int32_t bytes);
    void assign(program::ParamId id, std::span<const std::uint8_t> bytes);

    // Where pack() puts a record.
    struct Placed {
        Node* node;
        std::uint32_t at;
    };
    // The records of one script into a new block of `bytes`, whose other bytes are zero. Not while a script runs. A
    // record that lay in another block leaves it.
    Block pack(std::span<const Placed> records, std::size_t bytes);

    // What a snapshot copies.
    static constexpr std::size_t Saved = 4;
    std::array<const state::Heap*, Saved> saved() const { return {&records_, &fixed_, &strings_, &values_}; }
    const state::Heap& values() const { return values_; }

private:
    // One entry number. Generation 0: it has no state.
    struct Slot {
        program::Kind kind = program::Kind::Prototype;
        bool owed = false, wired = false;
        std::uint32_t generation = 0;
        union {
            void* at = nullptr;  // a Node, Port or Arc
            const void* state;   // a ParamValue, or the bits of an input parameter
        };
    };

    template <typename T>
    T* at(program::Ref id, program::Kind kind) const {
        if (id.index >= slots_.size())
            return nullptr;
        const Slot& s = slots_[id.index];
        return s.generation == id.generation && s.kind == kind ? static_cast<T*>(s.at) : nullptr;
    }
    template <typename T>
    const T* saved_at(program::Ref id, program::Kind kind) const {
        if (id.index >= slots_.size())
            return nullptr;
        const Slot& s = slots_[id.index];
        return s.generation == id.generation && s.kind == kind ? static_cast<const T*>(s.state) : nullptr;
    }

    void tell();
    bool lists(const Node& node, const program::Behavior& b) const;  // what `b` lists
    std::vector<program::BehaviorId> live(const std::vector<program::BehaviorId>& children) const;
    void leave(const Node& node);
    template <typename T, typename Word>
    void put(T& entry, const Word* T::*where, const Word* place);
    void drop(Slot& s, bool loose = false);
    void number(Node& graph);
    void let_go(Node& graph);
    void value_changed(program::Ref id);
    void mark_reach(const program::Module& m, Node& block);
    void find_reach(const program::Module& m, program::BehaviorId block, Reach& to) const;

    Block new_block(std::size_t bytes);
    void new_record(Node& node, const NodeShape& shape);
    // A word of a port or an input parameter, or a countdown, that lies in no record.
    template <typename Word>
    const Word* new_word(Word word);
    template <typename Word>
    void remove_word(const Word* word) { records_.remove(word, sizeof(Word)); }
    state::Heap& heap_of_values(ValueKind kind) { return kind == ValueKind::Address ? others_ : values_; }
    state::Heap& heap_of_bytes(ValueKind kind) {
        return kind == ValueKind::Fixed ? fixed_ : kind == ValueKind::Sized ? strings_ : others_;
    }
    void new_bytes(const ParamValue& value, std::int32_t size);
    const ParamValue* new_value(ValueKind kind);
    void remove_value(const ParamValue* value);

    // First, so that they go last.
    state::Heap records_{state::Area::Changing};
    state::Heap fixed_{state::Area::Changing}, strings_{state::Area::Changing}, values_{state::Area::Changing};
    state::Heap others_{state::Area::Derived};  // the values that are addresses
    std::vector<Slot> slots_;  // by entry number
    program::Pool<Node> nodes_;
    program::Pool<Port> ports_;
    program::Pool<Arc> arcs_;
    // The state of what is gone, for who has not heard yet: nothing in it is ever set.
    const NodeRecord* gone_;
    const std::uint32_t* gone_port_;
    const Countdown* gone_countdown_;
    std::uint64_t places_ = 0;
    std::uint64_t loose_ = 0;  // how many of them script_places leaves out
    std::uint64_t cleared_ = 0;
    bool no_reach_ = false;
    std::vector<program::ParamId> changed_values_;
    std::uint64_t forgotten_ = 0;  // how many were in it before
    std::vector<Node*> wide_;  // for rebuild_indexes, as of `listed_`
    std::uint64_t listed_ = UINT64_MAX;
    std::vector<program::Ref> moved_;  // not told yet
    std::vector<Follower*> followers_;
};

// The program and its scripts' state.
struct Scripts {
    program::Module module;
    Nodes nodes;
};

}  // namespace reck2::own
