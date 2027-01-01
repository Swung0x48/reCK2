#pragma once

// Snapshots of the scripts' state in memory: every node's record and every parameter's value, taken and put back in
// place. Everything lies in few pieces of memory that hold no address (the scripts' blocks, the arenas' chunks), so both
// are a copy per piece and nothing moves: links, objects, instances and tables of addresses stay right.
//
// - Where the pieces are and which entry's state lies where in them is the Map. The copies taken while no entry came,
//   went or moved share one. A copy put back after that goes entry by entry.
// - Values that belong to no script (an array's cells) come and go while a level runs. They have a list of their own:
//   as long as only they changed, everything else is still a copy per piece, and the next Map takes it over.
// - A script is known by its root's handle and structure version (Module::touch): a copy goes back only to the scripts it
//   was taken from, unedited. A value outside the scripts (an array's cell, an attribute's) can have gone and been made
//   again with its old CK_ID; it is found by that then.
// - A string, or whatever else has a size of its own, is kept with its size. One that is an address (value.hpp) is named
//   and nothing more: what it leads to is somebody else's to keep (engine_snapshot.hpp).
// - A record is taken where it lies, loose or in its script's block: packing belongs to compiling, and a copy fits both.
//
// A copy is taken of what the marks name (marks.hpp): what was written since the last one was taken or put back. Every
// other grain is the last copy's. Put back is what is marked, and the grains in which the copy is not the last one. Where
// nobody knows, everything is compared or written: the first time, after an edit, a new record or a move, and when
// somebody else took the marks away.
//
// Not kept, because running a script never changes it: whether an input is disabled; because nobody can see it between
// two frames: a graph's stack (record.hpp).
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
#include "reck2/own/shared_bytes.hpp"

namespace reck2::own {

class ScriptSnapshots;

// The bytes of values that have a size of their own, some values to a part.
struct ValueGroup {
    static constexpr std::size_t Values = 16;
    std::array<std::uint32_t, Values> ends{};  // of a group with fewer, the others are empty
    std::vector<std::uint8_t> bytes;

    std::span<const std::uint8_t> value(std::size_t i) const {
        const std::uint32_t begin = i == 0 ? 0 : ends[i - 1];
        return std::span(bytes).subspan(begin, ends[i] - begin);
    }
    bool operator==(const ValueGroup&) const = default;
};

class ScriptSnapshot {
public:
    std::size_t bytes() const;
    // The values that are addresses.
    const std::vector<program::ParamId>& addresses() const { return map_->addresses; }

private:
    friend class ScriptSnapshots;

    struct Root {
        program::BehaviorId id;
        std::uint32_t version;
        bool operator==(const Root&) const = default;
    };
    struct Piece {
        const std::byte* at;
        std::uint32_t bytes;
        std::uint32_t offset;
    };
    // The state of one entry: a record, the word of a port or link no list has, a value.
    struct Item {
        program::Ref entry;
        program::Kind kind;
        std::uint32_t object;  // its CK_ID
        program::Guid type;    // of a value
        const std::byte* at;   // nullptr: a value with a size of its own
        std::uint32_t offset;  // or its number among those, inside the scripts or among the loose ones
        std::uint32_t bytes;
    };
    // The values with a size of their own, by number.
    struct Sized {
        std::vector<ParamValue*> values;
        std::vector<program::ParamId> ids;
        MarkedParts marked;  // by number

        std::size_t groups() const { return (values.size() + ValueGroup::Values - 1) / ValueGroup::Values; }
    };
    // What belongs to the scripts. The maps made while only loose values changed share it.
    struct Inside {
        std::vector<Root> roots;  // by entry number, as the items
        std::vector<Item> items;
        Sized sized;
        std::vector<program::ParamId> addresses;
    };
    struct Map {
        std::uint64_t edits = 0;   // Module::edits, Nodes::places, script_places and value_changes when it was made
        std::uint64_t places = 0;
        std::uint64_t script_places = 0;
        std::uint64_t value_changes = 0;
        std::shared_ptr<const Inside> inside;
        // Those of the last map first, if they share `inside`: a place in the copy stays what it is.
        std::vector<Piece> pieces;
        std::uint32_t bytes = 0;
        std::vector<std::uint32_t> first_piece;            // that a grain of the copy begins in
        MarkedParts marked;                                // the grains
        std::vector<Item> loose;                           // the values that belong to no script
        Sized loose_sized;
        std::vector<program::ParamId> addresses;           // of the scripts first, then the loose ones
        std::vector<std::shared_ptr<ValueArena>> arenas;   // whose chunks are pieces: these stay
        bool separate = false;                             // a piece for each value
    };

    std::shared_ptr<const Map> map_;
    SharedBytes state_;  // the pieces
    SharedList<ValueGroup> sized_, loose_sized_;

    std::span<const std::uint8_t> sized(const Item& item, bool loose) const {
        return (loose ? loose_sized_ : sized_)[item.offset / ValueGroup::Values].value(item.offset % ValueGroup::Values);
    }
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
    explicit ScriptSnapshots(Scripts& scripts, Indirect indirect = {})
        : m_(scripts.module), nodes_(scripts.nodes), indirect_(std::move(indirect)) {}

    // Shares with the last one taken or put back what is the same.
    void take(ScriptSnapshot& into);
    // The next take or put_back goes by no mark. For a second look, which is there to find a write without one.
    void look_at_all() { marked_since_ = Never; }
    const std::vector<program::ParamId>& addresses() { return map()->addresses; }
    // Whether nothing came, went or moved since it was taken.
    bool in_place(const ScriptSnapshot& from) const { return from.map_ == map_ && current(*from.map_); }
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
    using Map = ScriptSnapshot::Map;
    using Item = ScriptSnapshot::Item;
    using Sized = ScriptSnapshot::Sized;
    static constexpr std::uint64_t Never = UINT64_MAX;

    struct Target {
        const std::byte* at;
        program::ParamId sized;
    };
    std::optional<Difference> match(const Item& item, const FindValue& find, std::span<const std::uint32_t> creating,
                                    std::vector<Target>* targets) const;
    bool current(const Map& layout) const;
    bool fits(const Map& layout) const;  // for the scripts, not for the loose values
    const std::shared_ptr<const Map>& map();
    std::shared_ptr<const Map> make_map() const;
    std::shared_ptr<const Map> make_map_again() const;  // the last one, with the loose values of today; null: not possible
    bool add_item(Map& map, std::vector<Item>& items, std::vector<program::ParamId>& addresses, program::Ref e,
                  program::Kind kind) const;
    void place(Map& map, std::size_t first_piece) const;
    // Whether the marks say what was written since the last copy, and that has its bytes where `map` has them.
    bool marks_hold(const Map& map) const;
    void take_state(const Map& map, SharedBytes& state, bool marked);
    void take_sized(const Sized& sized, SharedList<ValueGroup>& groups, bool marked);
    void put_state(const ScriptSnapshot& from, bool marked);
    void put_sized(const Sized& sized, const SharedList<ValueGroup>& from, const SharedList<ValueGroup>* last);
    // `name` calls its argument with numbers below `count`, and `f` is called with each of them once, in order.
    template <typename Name, typename F>
    void each_once(std::size_t count, const Name& name, const F& f);
    // The loose values of `map` that came or went since, or lie elsewhere, by number.
    const std::vector<std::uint32_t>& away(const std::shared_ptr<const Map>& map);

    const program::Module& m_;
    Nodes& nodes_;
    Indirect indirect_;
    std::shared_ptr<const Map> map_;  // the last one made
    ScriptSnapshot last_;             // the last one taken or put back
    struct {  // what away() found last, for the next restore of the same snapshot
        std::shared_ptr<const Map> map;
        std::uint64_t since = 0;  // Nodes::value_changes
        std::vector<std::uint32_t> list;
    } away_;
    std::uint64_t marked_since_ = Never;  // Marks::cleared when last_ was the world
    std::vector<ScriptSnapshot::Root> roots_;
    std::uint64_t edits_ = 0, script_places_ = 0;  // of roots_
    std::vector<std::uint64_t> once_;  // room
};

}  // namespace reck2::own
