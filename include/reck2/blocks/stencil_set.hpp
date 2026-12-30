#pragma once

// The stencils of one system as tools/stencils/make.py writes them: machine code, and what goes into its holes. A host that
// has a table of its own gives it to the Shelf (shelf.hpp).

#include <cstdint>
#include <span>
#include <string>

namespace reck2::blocks {

struct StencilHole {
    enum class What : std::uint8_t {
        Value,       // number n of the operation's values
        Bit,         // that as a bit, of 64 or of the 32 it is in
        BitLow,      // the lower half of those 64 bits,
        BitHigh,     // the upper one
        Next,        // Operation::next, ::other
        Other,
        Graph,       // Operations::Graph::at, ::queue; its number
        Queue,
        Procedure,
        Children,    // the addresses of its lists
        Priorities,
        Support,     // this set's support, from its begin
        Own,         // the stencil itself: its first part, its cold one
        OwnCold,
    };
    enum class How : std::uint8_t {
        Relative32,
        Absolute32,
        Absolute64,
        // arm64, each in an instruction's own bits: a jump's distance in 26 or 19 of them; an address as the distance of its page
        // from the instruction's, and its place in the page; a number, which has at most two halfwords that are not 0, and for
        // which the two instructions of an address are written anew.
        Branch26,
        Branch19,
        Page21,
        Low12,
        First16,
        Second16,
    };

    std::uint32_t at;  // in its part
    std::int32_t add;
    What what;
    How how;
    std::uint16_t n;
};
// From `at` on in a piece of code: how many bytes lie on the stack above its return address. Only where a system wants to be
// told (code_frames.hpp).
struct StackChange {
    std::uint32_t at, depth;
};
struct StencilPart {
    std::uint32_t at, size;    // in `code`
    std::uint32_t holes, count;  // in `holes`
    std::uint32_t stack, changes;  // in `stack`; it begins with nothing there
    bool goes_on;              // to Operation::next behind its last byte; without the jump there
};
struct StencilRow {
    const char* name;
    StencilPart first, cold;  // cold: what hardly ever runs lies elsewhere
    bool wide;                // it, or what it calls here, uses xmm6 to xmm15, which its caller's caller keeps (x64)
};
// A function of the C library or the compiler's that the stencils call: a jump there lies at `at` in the support.
struct StencilImport {
    std::uint32_t at;
    const char* name;
};
struct StencilSet {
    const char* engine;      // whose sites they are of (engine_name()),
    const char* options;     // and what these are compiled with (module_options())
    const char* fixed;       // hashes of lean::stencil_source: without a form,
    const char* source;      // and with all of `forms`
    const char* compiler;
    std::span<const char* const> forms;  // lean::form_line
    std::span<const StencilRow> rows;  // lean::fixed_stencils(), the forms, and large_stencils() or none of them
    std::span<const unsigned char> code;
    std::span<const StencilHole> holes;
    std::span<const StackChange> stack;
    // Functions and data that stencils share. The first `executable` bytes are code; all behind may be written.
    std::span<const unsigned char> support;
    std::uint32_t executable;
    std::uint32_t start;  // the function reck2_start (blocks/stencil.hpp)
    std::span<const StencilHole> support_holes;
    std::span<const StackChange> support_stack;
    std::span<const StencilImport> imports;
    // What its code may ask of the processor beyond the least one of its kind, which every engine is compiled for: words of
    // missing_features(), each with a space before the next. It decides neither results nor whether both fit together, so it
    // is no part of `options`.
    const char* features = "";
};
// Those of `features` that a processor with these extensions (InstructionSetExtensions of VxMath, which counts one only if the
// system lets it be used) does not have, as text; one that nobody here can ask for is missing everywhere. Empty: it has all.
std::string missing_features(const char* features, std::uint32_t extensions);
// The one that was compiled in (src/blocks/stencils/built_in.cmake); null: there was none for this system.
const StencilSet* stencil_set();
namespace indexed {
const StencilSet* stencil_set();
}

}  // namespace reck2::blocks
