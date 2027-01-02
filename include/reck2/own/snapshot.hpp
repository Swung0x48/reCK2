#pragma once

// Snapshots of the scripts' state in memory: every node's record and every parameter's value, taken and put back in
// place. All of it lies in a few heaps (nodes.hpp), and a snapshot is a copy of these (state/copies.hpp): taking one copies
// the small blocks that were written since the last one, putting it back writes those and the ones in which it is another
// than the last. Nothing moves: links, objects, instances and tables of addresses stay right. The heaps go back with what
// lies in them, so a string that grew is where and as long as it was; whoever keeps its address is told (Follower).
//
// - The entries are no state. Which entry has its state where is the Layout, which the copies taken while no entry came,
//   went or moved share. It names differences, and says what a copy put back after that has for each entry: that goes entry
//   by entry, and leaves the heaps as they are.
// - Values that belong to no script (an array's cells) come and go while a level runs. That is ordinary: the host makes
//   again who died and deletes who came, and the copy is put back whole. Who was made again gets the value that lies where
//   the one before it had its own. For one thing the numbers have to agree: a value the copy does not know makes it go entry
//   by entry.
// - A script is known by its root's handle and structure version (Module::touch): a copy goes back only to the scripts it
//   was taken from, unedited. A value outside the scripts (an array's cell, an attribute's) can have gone and been made
//   again with its old CK_ID; it is found by that then.
// - A value that is an address (value.hpp) is named and nothing more: what it leads to is somebody else's to keep
//   (engine_snapshot.hpp). Neither it nor where it lies is in the saved heaps.
//
// Where nobody knows what was written since the last copy, everything is compared or written: the first time, and when
// somebody else took the marks away.
//
// Not kept, because nobody can see it between two frames: a graph's stack (record.hpp).
//
// Between two frames only: neither while a script runs. What an instance remembers of where its graphs stand has to go
// before a copy is put back (ScriptRunner::touched).

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "reck2/own/nodes.hpp"
#include "reck2/state/copies.hpp"

namespace reck2::own {

class ScriptSnapshots;

class ScriptSnapshot {
public:
    std::size_t bytes() const;
    // The values that are addresses.
    const std::vector<program::ParamId>& addresses() const { return loose_->addresses; }

private:
    friend class ScriptSnapshots;

    struct Root {
        program::BehaviorId id;
        std::uint32_t version;
        bool operator==(const Root&) const = default;
    };
    // Where the state of one entry is: a record, the word of a port or link no list has, a value.
    struct Item {
        program::Ref entry;
        program::Kind kind;
        std::uint32_t object;     // its CK_ID
        program::Guid type;       // of a value
        const std::byte* at;      // a value's ParamValue
        std::uint32_t bytes;      // of a value none: its ParamValue has them
    };
    // What belongs to the scripts, by entry number.
    struct Inside {
        std::uint64_t edits, script_places;  // Module::edits and Nodes::script_places when it was made
        std::vector<Root> roots;
        std::vector<Item> items;
        std::vector<std::uint32_t> sized;  // of the items, the values with a size of their own, by where they lie
        std::vector<program::ParamId> addresses;
    };
    // The values that belong to no script.
    struct Loose {
        std::shared_ptr<const Inside> inside;
        std::uint64_t places, value_changes;
        std::vector<Item> items;
        std::vector<program::ParamId> addresses;  // those of the scripts first
    };

    const Nodes* nodes_ = nullptr;
    std::shared_ptr<const Inside> inside_;
    std::shared_ptr<const Loose> loose_;
    std::array<state::Copy, Nodes::Saved> copies_;

    void read(const Item& item, std::vector<std::uint8_t>& to) const;
    ParamValue value(const Item& item) const;  // as it was
};

// Where two states part.
struct Difference {
    enum class What : std::uint8_t {
        Script,  // in one of them only, or edited since
        Gone,    // an entry that is in one of them only, or of another size
        State,
    };
    What what;
    program::Ref entry;
    program::Kind kind;
    std::uint32_t object;    // its CK_ID when the snapshot was taken
    std::uint32_t byte = 0;  // of a record or a value: the first that differs
};
std::string text(const program::Module& m, const Difference& difference);

class ScriptSnapshots {
public:
    // Some registered subtypes can contain pointers even with a plain copier.
    using Indirect = std::function<bool(program::ParamId)>;
    explicit ScriptSnapshots(Scripts& scripts, Indirect indirect = {});

    // Shares with the last one taken or put back what is the same.
    void take(ScriptSnapshot& into);
    // The next take or put_back goes by no mark. For a second look, which is there to find a write without one.
    void look_at_all() { marked_since_ = Never; }
    // For tests, before every take and put_back: what was written without a mark since the last one. From the first time on
    // a block that is called gets no marks for all it can write, so each write has to have its own.
    std::optional<std::string> unmarked();
    const std::vector<program::ParamId>& addresses() { return layout()->addresses; }
    // Whether nothing came, went or moved since it was taken.
    bool in_place(const ScriptSnapshot& from) const { return from.loose_ == loose_ && current(); }
    // Whether the scripts are those of `from`.
    std::optional<Difference> check(const ScriptSnapshot& from);
    // The value a CK_ID names now; empty: none.
    using FindValue = std::function<program::ParamId(std::uint32_t object)>;
    // Match the value layout without writing. Only planned, plain CK cells may be absent.
    std::optional<Difference> check_values(const ScriptSnapshot& from, const FindValue& find,
                                           std::span<const std::uint32_t> creating);
    std::optional<Difference> put_back(const ScriptSnapshot& from, const FindValue& find = {});

    // A value made again with its old CK_ID is the same one.
    static std::optional<Difference> compare(const ScriptSnapshot& a, const ScriptSnapshot& b);

private:
    using Item = ScriptSnapshot::Item;
    using Inside = ScriptSnapshot::Inside;
    using Loose = ScriptSnapshot::Loose;
    static constexpr std::uint64_t Never = UINT64_MAX;

    // The entry that has the state of an item now.
    std::optional<Difference> match(const Item& item, const FindValue& find, std::span<const std::uint32_t> creating,
                                    std::vector<program::Ref>* to) const;
    bool fits(const Inside& inside) const { return inside.edits == m_.edits() && inside.script_places == nodes_.script_places(); }
    bool current() const { return loose_ && fits(*loose_->inside) && loose_->places == nodes_.places(); }
    const std::shared_ptr<const Loose>& layout();
    bool kind_changes(program::ParamId id);
    void add_item(std::vector<Item>& items, std::vector<program::ParamId>& addresses, program::Ref e, program::Kind kind) const;
    std::shared_ptr<const Loose> new_layout() const;
    std::shared_ptr<const Loose> next_layout() const;  // the last one, with the loose values of today
    bool marks_hold() const { return marked_since_ == nodes_.cleared(); }
    // The loose values of `from` that came or went since, by number.
    const std::vector<std::uint32_t>& away(const std::shared_ptr<const Loose>& from);
    // Whether there is a loose value that the snapshot of the last away() does not know and that is none of `found`.
    bool has_others(std::span<const program::Ref> found);
    void put_whole(const ScriptSnapshot& from, std::span<const program::Ref> found);
    // `bytes`: room that the items share.
    void put_item(const ScriptSnapshot& from, const Item& item, program::Ref to, std::vector<std::uint8_t>& bytes);

    const program::Module& m_;
    Nodes& nodes_;
    Indirect indirect_;
    std::shared_ptr<const Loose> loose_;  // the last one made
    std::vector<state::Copies> copies_;   // by Nodes::saved
    struct {  // what away() found last, for the next restore of the same snapshot
        std::shared_ptr<const Loose> from;
        std::uint64_t since = 0;  // Nodes::value_changes
        std::vector<std::uint32_t> list;
        std::vector<program::ParamId> others;  // that it does not know; some have gone again
    } away_;
    std::uint64_t marked_since_ = Never;  // Nodes::cleared when the last copy was the world
    std::vector<ScriptSnapshot::Root> roots_;
    std::uint64_t edits_ = 0, script_places_ = 0;  // of roots_
};

}  // namespace reck2::own
