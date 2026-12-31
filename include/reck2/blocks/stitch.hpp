#pragma once

// Printed code without a compiler (docs/spec/native-code.md section 10): the operations of a script (lean/stencils.hpp) are
// put together from stencils (stencil_set.hpp). The result is a native::Code like one out of a library.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "reck2/blocks/sites.hpp"
#include "reck2/lean/cache.hpp"
#include "reck2/lean/library.hpp"
#include "reck2/lean/native.hpp"

namespace reck2::blocks {

class StencilCode;
struct StencilSet;

// It owns the memory its code lies in.
class Stitcher {
public:
    // `stencils`: whose they are, and whether this processor can run them, is looked at here, and they are there for as long as this is; null: there are none.
    // `counted`: see Shelf's head_of.
    Stitcher(const StencilSet* stencils, bool counted);
    ~Stitcher();
    Stitcher(const Stitcher&) = delete;
    Stitcher& operator=(const Stitcher&) = delete;

    // The one of this process for engines of this head, on whatever threads: scripts of one key that could run out of one
    // library are stitched once. It goes with the last engine that has it. `head`, `counted`: see Shelf's head_of.
    static std::shared_ptr<Stitcher> shared(const StencilSet* stencils, const lean::Head& head, bool counted);

    // Why nothing can be stitched here; empty: it can. `indexed`: known once such a script was asked for.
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
    std::mutex making_;  // one script at a time; what is made is never written again
    std::vector<std::unique_ptr<const Made>> made_;
};

}  // namespace reck2::blocks
