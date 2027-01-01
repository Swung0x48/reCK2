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
// A record is loose at first, in memory of its own (blocks.hpp). pack() puts those of one script side by side into its
// block. A value is somewhere else and stays there, whatever happens to its script (value.hpp).
//
// Where a record, a port's word or a countdown lies now is in one small object per entry (Node, Port, Arc), which stays
// where it is as long as the entry lives. Whoever follows those need not hear of moves; whoever keeps the address itself
// is told (Follower).
//
// Whoever writes says so first: write() gives what it writes through and marks it (marks.hpp), open() marks all that
// running a script can write, for the code that runs it.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "reck2/own/blocks.hpp"
#include "reck2/own/marks.hpp"
#include "reck2/own/record.hpp"
#include "reck2/own/value.hpp"
#include "reck2/program/program.hpp"
#include "reck2/program/stable.hpp"

namespace reck2::own {

// Derived from the live record. Only multiword lists need an index. Never packed or saved.
struct NodeIndex {
    SparseSet active, waiting;  // nonempty mask words
    SparseSet inputs, outputs;  // open ports
    SparseSet delayed;          // link positions in the graph, including orphan waits
    bool tracks_delays = false;
};

// An address of state that hands its const on: through a const Node nothing of its record can be written.
template <typename T>
class StateAt {
public:
    StateAt(T* at = nullptr) : at_(at) {}
    operator T*() { return at_; }
    operator const T*() const { return at_; }
    T* operator->() { return at_; }
    const T* operator->() const { return at_; }

private:
    T* at_;
};

// The same for the bits that lie in a graph's record.
class NodeBits : RunBits {
public:
    NodeBits() = default;
    NodeBits(const RunBits& bits) : RunBits(bits) {}
    // For CKBehavior, which writes by them once it has said so.
    const RunBits* address() const { return this; }

    using RunBits::active;
    using RunBits::Flags;
    using RunBits::flags;
    using RunBits::waiting;
    using RunBits::word_number;
    void set_active(bool on) { RunBits::set_active(on); }
    void set_waiting(bool on) { RunBits::set_waiting(on); }
    void set(std::uint32_t flags, bool on) { RunBits::set(flags, on); }
};

// What running a script can write, by the places of its marks: its records, the values of its blocks and operations with
// their destinations, and those it reads, which a block gets by address too.
struct Reach {
    std::uint64_t edits = 0, places = 0;  // Module::edits and Nodes::script_places when it was found
    bool all = false;                     // it leads into another script, or to a value that belongs to none
    std::vector<Marks::Place> memory, objects;
};

// The state of a behavior.
struct Node {
    StateAt<NodeRecord> record;  // never null; of one that is gone: nobody's
    NodeBits bits;               // in the masks of `graph`; without one in the node's own flags
    StateAt<ChildMasks> masks;   // of a graph: those of the record
    program::BehaviorId id;        // empty: gone
    std::uint64_t opened = 0;      // of a script: Marks::cleared when Nodes::open marked what it can write
    // Of a graph that generic code runs: what is still to do, the top last.
    std::vector<program::BehaviorId> stack;

    Block memory;                      // where the record lies
    std::vector<program::IoId> ports;  // inputs, then outputs, as they lie in the record
    std::vector<program::LinkId> links;
    std::vector<program::BehaviorId> children;  // by their numbers in the masks
    Node* graph = nullptr;
    std::unique_ptr<NodeIndex> index;
    std::unique_ptr<Reach> reach;  // of a script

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

    void lies_at(NodeRecord* at) {
        record = at;
        masks = at->masks();
        if (!graph)
            bits = RunBits{{&at->flags, program::behavior_flags::Active}, {&at->flags, program::behavior_flags::WaitsForMessage}};
    }
    // All that behavior_flags::StateMask names.
    std::uint32_t flags() const { return static_cast<std::uint32_t>(record->flags) | bits.flags(); }
    void add_flags(std::uint32_t flags) {
        record->flags |= flags & ~RunBits::Flags;
        bits.set(flags, true);
    }
    void drop_flags(std::uint32_t flags) {
        record->flags &= ~std::uint64_t{flags & ~RunBits::Flags};
        bits.set(flags, false);
    }

    std::uint32_t* port(std::size_t i) { return record->inputs() + i; }
    Countdown* countdown(std::size_t i) { return record->countdowns() + i; }
    const std::uint32_t* port(std::size_t i) const { return inside<std::uint32_t>(NodeRecord::port_at(i)); }
    const std::uint32_t* output(std::size_t i) const { return port(record->shape.inputs + i); }
    const Countdown* countdown(std::size_t i) const { return inside<Countdown>(NodeRecord::countdown_at(record->shape, i)); }
    // Which word of the record; NoIndex: it lies elsewhere.
    std::uint32_t place(const std::uint32_t* port) const;
    std::uint32_t place(const Countdown* countdown) const;

private:
    template <typename T>
    const T* inside(std::size_t offset) const {
        const NodeRecord* const at = record;
        return reinterpret_cast<const T*>(reinterpret_cast<const std::byte*>(at) + offset);
    }
};

// What stands for a node that is gone: its state is in `record`.
inline Node nobody(NodeRecord& record) {
    Node node;
    node.lies_at(&record);
    return node;
}

struct Port {
    StateAt<std::uint32_t> word;
    program::IoId id;
    bool alone = false;  // in no record
    Node* wide = nullptr;  // only for a list of more than one word of ports

    void write(std::uint32_t flags) {
        *word = flags;
        if (wide)
            wide->port_changed(wide->place(word), flags != 0);
    }
    void set(bool on) { write(on ? PortActive : 0); }
};

struct Arc {
    StateAt<Countdown> down;
    program::LinkId id;
    bool alone = false;
    Node* graph = nullptr;

    void wait(bool on) {
        down->waiting = on;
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
    Nodes() = default;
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
        return n ? static_cast<const NodeRecord*>(n->record) : nullptr;
    }
    const std::uint32_t* port(program::IoId id) const {
        const Port* const p = find(id);
        return p ? static_cast<const std::uint32_t*>(p->word) : nullptr;
    }
    const Countdown* countdown(program::LinkId id) const {
        const Arc* const a = find(id);
        return a ? static_cast<const Countdown*>(a->down) : nullptr;
    }
    // For who keeps the address and marks what is written through it in another way: the instances of the runner, by
    // open() before every run, and the objects of sdk/ck, by write() in the members that write.
    Node* kept(program::BehaviorId id) const { return at<Node>(id, program::Kind::Behavior); }
    Port* kept(program::IoId id) const { return at<Port>(id, program::Kind::Io); }
    Arc* kept(program::LinkId id) const { return at<Arc>(id, program::Kind::Link); }
    ParamValue* value(program::ParamId id) const { return at<ParamValue>(id, program::Kind::Param); }
    // An input parameter has no value; its state is the bits of its flag word.
    std::uint32_t* bits(program::ParamInId id) const { return at<std::uint32_t>(id, program::Kind::ParamIn); }

    // To write the state of an entry: its record with the bits its graph has of it, its word, its bytes.
    Node* write(program::BehaviorId id);
    Port* write(program::IoId id);
    Arc* write(program::LinkId id);
    std::uint8_t* write(program::ParamId id) { return write(*value(id)); }
    // A value of a size of its own has its mark where it says that size.
    std::uint8_t* write(ParamValue& v) {
        if (!marks_.all()) {
            if (v.kind == ValueKind::Fixed)
                marks_.add(v.data(), static_cast<std::size_t>(v.size));
            else
                marks_.add_object(&v);
        }
        return v.data_.get();
    }
    // For who has the address already (kept).
    void mark(program::BehaviorId id) {
        if (!marks_.all())
            write(id);
    }
    // Before code runs that writes the state of this script by itself. Once is enough until the marks are taken away;
    // after an edit they are not asked.
    void open(const program::Module& m, program::BehaviorId script) {
        if (Node* const node = kept(script); node && node->opened != marks_.cleared())
            open(m, *node);
    }
    Marks& marks() { return marks_; }
    const Marks& marks() const { return marks_; }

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

    // What the type of a value says of it, and so where its bytes lie (value.hpp). For whoever knows the types, before
    // the value has any.
    void settle(program::ParamId id, ValueKind kind);
    // A value that belongs to no script has another type of the same kind.
    void retyped(program::ParamId id) {
        ++places_, ++loose_;
        value_changed(id);
    }
    // Another size gives the value new bytes, all zero, in another place, and says so; the same size keeps them.
    void resize(program::ParamId id, std::int32_t bytes);
    void assign(program::ParamId id, std::span<const std::uint8_t> bytes);
    // Values settled from now on lie in an arena of their own, until the scope ends: those of one file.
    class FileValues {
    public:
        explicit FileValues(Nodes& nodes);
        ~FileValues();
        FileValues(const FileValues&) = delete;
        FileValues& operator=(const FileValues&) = delete;

    private:
        Nodes& nodes_;
        std::shared_ptr<ValueArena> outer_;
    };

    // Where pack() puts a record.
    struct Placed {
        Node* node;
        std::uint32_t at;
    };
    // The records of one script into a new block of `bytes`, whose other bytes are zero. Not while a script runs. A
    // record that lay in another block leaves it.
    Block pack(std::span<const Placed> records, std::size_t bytes);

private:
    // One entry number. Generation 0: it has no state.
    struct Slot {
        program::Kind kind = program::Kind::Prototype;
        std::uint32_t generation = 0;
        void* at = nullptr;
    };

    template <typename T>
    T* at(program::Ref id, program::Kind kind) const {
        if (id.index >= slots_.size())
            return nullptr;
        const Slot& s = slots_[id.index];
        return s.generation == id.generation && s.kind == kind ? static_cast<T*>(s.at) : nullptr;
    }

    bool lists(const Node& node, const program::Behavior& b) const;  // what `b` lists
    std::vector<program::BehaviorId> live(const std::vector<program::BehaviorId>& children) const;
    void take(Node& node, const NodeRecord& from);
    void leave(const Node& node);
    template <typename T, typename Word>
    void put(T& entry, StateAt<Word> T::*where, program::Pool<Word>& own, Word* place);
    void drop(Slot& s, bool loose = false);
    void number(Node& graph);
    void let_go(Node& graph);
    void tell();
    void value_changed(program::Ref id);
    void open(const program::Module& m, Node& script);
    void find_reach(const program::Module& m, program::BehaviorId root, Reach& to) const;

    std::vector<Slot> slots_;  // by entry number
    program::Pool<Node> nodes_;
    program::Pool<Port> ports_;
    program::Pool<Arc> arcs_;
    program::Pool<std::uint32_t> words_;  // of ports alone, and the bits of input parameters
    program::Pool<Countdown> countdowns_;
    program::Pool<ParamValue> values_;
    std::shared_ptr<ValueArena> arena_ = std::make_shared<ValueArena>();  // outside a file: what code makes
    // The state of what is gone, for who has not heard yet: nothing in it is ever set.
    NodeRecord gone_;
    std::uint32_t gone_port_ = 0;
    Countdown gone_countdown_;
    std::uint64_t places_ = 0;
    std::uint64_t loose_ = 0;  // how many of them script_places leaves out
    Marks marks_;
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
