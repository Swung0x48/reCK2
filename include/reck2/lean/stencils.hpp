#pragma once

// Stencils (docs/spec/native-code.md section 10): the steps of printed code as pieces of machine code with holes where the
// printer writes a script's constants. The same texts make both (src/lean/steps.hpp, site_text.hpp), so what is put together from stencils does
// what the printed code of the same script does. Here is which stencils there are, their C++ for the tool that compiles
// them (tools/stencils), and the list of them a script is put together from.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "reck2/lean/indexed_stencils.hpp"
#include "reck2/lean/print_cpp.hpp"

namespace reck2::lean {

// Everything of a block's site but the script's own places and numbers: blocks that are alike in it share a stencil.
struct SiteForm {
    Source::Function function;
    bool asked = true;          // may_be_left_after
    std::uint32_t outputs = 0;  // of a site that runs at rest only: an ordinary call's are handed over
    SiteShape shape;            // Place::at, ports and manager: which of the holes, from FirstPlace on
    static constexpr std::uint32_t FirstPlace = 3;  // before them: the block's number, its number in its graph, that as a bit

    std::vector<std::uint32_t> words() const;
    std::string name() const;  // the kind of block
};
// `values`: what goes into the holes, as many as there are.
SiteForm site_form(const Source& source, const Body::Child& child, std::uint32_t number, const SiteShape& shape, std::vector<std::int32_t>& values);
// One line a form, `name: words`; and back. None: it is no such line, or names a block or an operation that is not in the
// tables.
std::string form_line(const SiteForm& form);
std::optional<SiteForm> read_form(std::string_view line);

// The number of a stencil is its place in a set: the fixed ones, then one for each form.
std::vector<std::string> fixed_stencils();  // their names
// Behind them in the set of a machine whose registers have 32 bits: the steps for a graph with more children, outputs of one
// child or delays than that.
std::vector<std::string> large_stencils();
std::string stencil_source(std::span<const SiteForm> forms);
std::string stencil_digits(std::span<const SiteForm> forms);  // a hash of that text

// A separate translation unit, convention and support image for indexed graphs.
std::string indexed_source(std::span<const SiteForm> forms);
std::string indexed_digits(std::span<const SiteForm> forms);
enum class IndexedStep : std::uint32_t { Begin, Dispatch, Tail, Return, End, Visit, Call, Kernel, Count };

struct IndexedProgram {
    std::vector<native::regions::Procedure> procedures;
    std::vector<native::regions::Child> children;
    std::vector<native::regions::Output> outputs;
    std::vector<native::regions::Target> targets;
};

// The forms a set has stencils for, by their words.
class FormSet {
public:
    virtual std::optional<std::uint32_t> find(std::span<const std::uint32_t> words) const = 0;  // the stencil's number
    // The number of the first of large_stencils(); none: every graph runs by the others.
    virtual std::optional<std::uint32_t> large() const { return std::nullopt; }

protected:
    ~FormSet() = default;
};

// A script as stencils. Nothing in it is an address or belongs to this process.
struct Operations {
    static constexpr std::uint32_t Nowhere = 0xFFFFFFFF;

    struct Operation {
        std::uint32_t stencil = 0;
        std::uint32_t next = Nowhere;   // where it goes on, an operation's number
        std::uint32_t other = Nowhere;  // where else; of a graph's call: where that graph begins
        std::uint32_t graph = 0;        // whose places it uses
        std::uint32_t values = 0;       // where its own begin in the list of all
    };
    struct Graph {
        std::uint32_t at = 0, queue = 0;      // offsets of its records
        std::uint32_t begin = 0;              // an operation's number
        std::vector<std::uint32_t> children;  // where each begins
        std::vector<std::int32_t> priorities;  // empty: all alike
    };
    std::vector<Operation> list;
    std::vector<std::int32_t> values;
    std::vector<Graph> graphs;  // by procedure; [0] is the script's own
    std::vector<std::uint32_t> sections;  // ends of bounded groups of indexed stencils
};
// For a script that can_print() and whose sites all have a stencil. `counted`: the code says of every site and child graph
// that it runs (native::Host::visited).
Operations operations_of(const Compiled& script, const Placement& placement, const FormSet& forms, bool counted);
Operations indexed_operations(const Compiled& script, const Placement& placement, const FormSet& forms, bool counted,
                              IndexedProgram& program);
// The blocks of the script that have a site for which there is no stencil. To be asked before operations_of, which wants
// them taken out of the placement: they run by a call.
std::vector<std::uint32_t> without_stencil(const Compiled& script, const Placement& placement, const FormSet& forms);

}  // namespace reck2::lean
