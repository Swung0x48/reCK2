#pragma once

// Printed code without a compiler (docs/spec/native-code.md section 10): the operations of a script (lean/stencils.hpp) are
// put together from stencils (stencil_set.hpp). The result is a native::Code like one out of a library.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "reck2/blocks/sites.hpp"
#include "reck2/lean/cache.hpp"
#include "reck2/lean/native.hpp"

namespace reck2::blocks {

class StencilCode;
struct StencilSet;

// One for each engine; it owns the memory its code lies in.
class Stitcher {
public:
    // `stencils`: whose they are, and whether this processor can run them, is looked at here, and they are there for as long as this is; null: there are none.
    // `counted`: see Shelf's head_of.
    Stitcher(const StencilSet* stencils, bool counted);
    ~Stitcher();
    Stitcher(const Stitcher&) = delete;
    Stitcher& operator=(const Stitcher&) = delete;

    // Why nothing can be stitched here; empty: it can.
    const std::string& why_not(bool indexed = false) const { return indexed && why_not_.empty() ? indexed_error_ : why_not_; }

    struct Made {
        std::vector<std::uint32_t> key;
        lean::native::Code code{};
        std::vector<std::uint32_t> by_call;  // blocks with a site that no stencil is there for
        std::unique_ptr<lean::IndexedProgram> indexed;
        std::size_t operations = 0;
        std::size_t bytes = 0;
        double microseconds = 0;
    };
    // For a script that can_print(); `key`: its key_of. The sites without a stencil are taken out of `sites`, since those
    // blocks run by a call. Null: there is no room for it.
    const Made* make(const lean::Compiled& script, Sites& sites, const std::vector<std::uint32_t>& key);

private:
    std::string why_not_, indexed_error_;
    std::unique_ptr<StencilCode> code_, indexed_;
    const bool counted_;
    std::vector<std::unique_ptr<const Made>> made_;
};

}  // namespace reck2::blocks
