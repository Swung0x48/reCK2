#pragma once

// The printer (docs/spec/native-code.md): the bodies of one script as C++.
// Level 1: each body's instruction list unrolled, a child graph a function of
// its own, a block with a site (BlockRow::site) its own source compiled for
// this one block (blocks/site_view.hpp). A pure function of its arguments.
//
// What it does not know is where things lie: that is the host's Placement.

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "reck2/lean/block_table.hpp"
#include "reck2/lean/cache.hpp"
#include "reck2/program/ids.hpp"

namespace reck2::lean {

// Where a value is.
struct Place {
    enum class Where : std::uint32_t {
        None,      // only the block's own interface has it
        State,     // at an offset of the script's block
        Ref,       // at the address with this number in Frame::ref
        NoSource,  // nowhere: an input that has no source, and stays without until the wiring changes
    };
    Where where = Where::None;
    std::uint32_t at = 0;
    std::uint32_t size = 0;  // bytes; 0 of None

    bool operator==(const Place&) const = default;
};

// What of a block's wiring is compiled into its site.
struct SiteShape {
    struct Operand {
        Place place;
        program::Guid type;            // inputs, outputs
        std::uint32_t object_class = 0;  // outputs: the class of the objects its type names
        bool from_float = false;       // inputs: the type is derived from a float
        std::vector<Place> copies;     // outputs: where a write goes besides, in order

        bool operator==(const Operand&) const = default;
    };
    std::vector<Operand> in, out, local;
    std::vector<std::uint32_t> ports;  // offsets of the inputs' words
    Place target;
    std::uint32_t target_class = 0;        // of the objects its type names; 0: the block has no target
    std::uint32_t manager = 0;             // number of its address in Frame::ref; of a kind whose row names one
    const OperationRow* operation = nullptr;  // of a kind that runs one (RunsOp)
    bool swapped = false;                  // its inputs change places

    bool operator==(const SiteShape&) const = default;
};

// The layout of a script's block: offsets of the records of native.hpp.
class Placement {
public:
    virtual std::uint32_t graph(std::uint32_t procedure) const = 0;    // a native::Graph
    virtual std::uint32_t queue(std::uint32_t procedure) const = 0;    // a native::Queue
    virtual std::uint32_t port(std::uint32_t io) const = 0;            // 32 bits
    virtual std::uint32_t countdown(std::uint32_t link) const = 0;     // a native::Countdown
    // The shape of a block; null: it gets no site.
    virtual const SiteShape* site(std::uint32_t behavior) const = 0;
    // What the script itself calls them, for comments; empty: nobody knows. No part of the key: two scripts that share
    // their code may have other names.
    virtual std::string behavior_name(std::uint32_t /*behavior*/) const { return {}; }
    virtual std::string port_name(std::uint32_t /*io*/) const { return {}; }

protected:
    ~Placement() = default;
};

// Whether a block of this kind can have a site at all.
bool may_have_site(const Source::Function& function);
// Whether printed code asks after this child whether it is to be left. Not after a site that only touches its own part
// of the script, and all of that by address; `site`: its shape, null without one.
bool may_be_left_after(const Source& script, const Body::Child& child, const SiteShape* site);

// Everything the printed code holds as a constant, and first which printer it is of (printer_revision.cmake). It is read
// off the structure and the layout: whoever only looks a script up does not compile it.
std::vector<std::uint32_t> key_of(const Compiled& script, const Placement& placement);
// 16 hexadecimal digits, a hash of the key: the end of a printed script's file name, and of the name its native::Code has.
std::string key_digits(std::span<const std::uint32_t> key);
std::string code_symbol(std::string_view digits);

// Not if a graph of it has no body, or more than 64 links with a delay.
bool can_print(const Compiled& script);
// The C++; `name` is an identifier. Empty if it cannot be printed.
std::string print_cpp(const std::string& name, const Compiled& script, const Placement& placement);

}  // namespace reck2::lean
