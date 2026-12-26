#pragma once

// The scripts' state as bytes that leave the process: written here, read into other scripts of the same structure, on
// another machine, by another compiler. A snapshot in memory (snapshot.hpp) goes back only where it came from.
//
// The bytes, little-endian, in words of 32 bits; a text is its length or NoText, then its bytes, filled up to a word:
//
//   Magic | Format | text: the needs the host declares
//   names    a count, then of each: What | class | text | number
//   scripts  a count, then of each root: its name | the key of its structure, 2 words | the state of its entries
//   loose    a count, then of each entry with state that is in no root: its name | type, 2 words | its state
//   then what others add (script_section.hpp)
//
// The state of an entry, by its kind:
//
//   behaviour              flags (RecordFlags), those its graph's masks hold among them
//   port                   its word
//   link                   countdown, 1 << 16 if it waits
//   input parameter        its state bits
//   parameter              its state bits | ValueKind | of an address whether it is null, else the size and the bytes
//
// - No entry number, CK_ID, generation or address is in it. The entries of a script come in the order of a walk that
//   goes by its lists alone; everything else, also what a value names, is a row of the names: an object is its class, its
//   name and which one of those it is, by CK_ID; a message or an attribute its name.
// - How a script is laid out in memory is not in it either, so a layout may change without a new Format.
// - A value that is an address is not kept. Whoever makes the objects makes it too, before.
//
// Between two frames only, as a snapshot in memory.

#include <compare>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "reck2/own/nodes.hpp"

namespace reck2::own {

// What a number stands for that means something else in another world.
struct Named {
    enum class What : std::uint32_t {
        Number,  // itself
        Object,
        Message,
        Attribute,
        Text,  // no number: the value is text, and nothing after its end counts
    };
    What what = What::Number;
    std::uint32_t object_class = 0;
    program::Name name;
    std::uint32_t number = 0;  // of a Number; of an Object: how many of its class and name come before it

    auto operator<=>(const Named&) const = default;
};

// Who knows the world and its types.
class World {
public:
    // What each word of a value of this type is.
    virtual Named::What what(program::Guid type) = 0;
    virtual Named name(Named::What what, std::uint32_t number) = 0;
    virtual std::optional<std::uint32_t> number(const Named& name) = 0;
    // A text as the bytes have it, and back.
    virtual std::string written(const std::string& text) { return text; }
    virtual std::string here(const std::string& text) { return text; }

protected:
    ~World() = default;
};

// All that decides which entries a script has and in which order they are walked, and what they are.
std::uint64_t structure_key(const program::Module& m, program::BehaviorId root);

struct ScriptOutline {
    program::BehaviorId root;
    std::uint64_t key;                  // structure_key
    std::vector<program::Ref> entries;  // in the order of the walk
};

// All entries with state, in the order of the bytes: the scripts, and what is in none. Both by CK_ID, which is the order of
// their making. Whoever reads the same bytes in several passes makes it once.
class StateOutline {
public:
    explicit StateOutline(const Scripts& scripts);
    // Whether the scripts have had no edit since, nor an entry more or less.
    bool of(const Scripts& scripts) const;

    std::vector<ScriptOutline> scripts;
    std::vector<program::Ref> loose;

private:
    std::uint64_t edits_, turnover_;  // Module::edits, Nodes::turnover
};

class StateWriter {
public:
    explicit StateWriter(World& world) : world_(world) {}
    World& world() const { return world_; }

    void word(std::uint32_t value);
    void bytes(std::span<const std::uint8_t> bytes);  // filled up to a word
    void text(const program::Name& text);
    void name(Named::What what, std::uint32_t number);

    // The head, the names that were used, and what was written.
    std::vector<std::uint8_t> finish(const std::string& needs) const;

private:
    World& world_;
    std::vector<std::uint8_t> out_;
    std::vector<Named> names_;
    std::map<std::pair<Named::What, std::uint32_t>, std::uint32_t> numbers_;
};

// Refuses once, with the first reason; all it gives after that is zero.
class StateReader {
public:
    StateReader(World& world, const std::string& needs, std::span<const std::uint8_t> bytes);
    World& world() const { return world_; }

    std::uint32_t word();
    std::span<const std::uint8_t> bytes(std::size_t size);
    program::Name text();
    std::uint32_t name(Named::What what);  // its number here

    void refuse(std::string why);
    bool good() const { return why_.empty(); }
    bool at_end() const { return in_.empty(); }
    const std::string& why() const { return why_; }

private:
    World& world_;
    std::span<const std::uint8_t> in_;
    struct Known {
        Named::What what;
        std::uint32_t number;
    };
    std::vector<Known> names_;
    std::string why_;
};

void write_state(StateWriter& out, const Scripts& scripts);

// Check says whether these scripts take the bytes and writes nothing; Write is for bytes that passed it. Values comes
// before both where values that are addresses are still to be made: it writes the other ones, for whoever makes them.
enum class Pass { Values, Check, Write };
void read_state(StateReader& in, Scripts& scripts, const StateOutline& here, Pass pass);

}  // namespace reck2::own
