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

// Its code lies in blocks of memory. When one is full, what no script has any more goes, and the next one is filled: one that
// has emptied, else a new one.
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

    // Why nothing can be stitched here; empty: it can.
    std::string why_not(bool indexed = false) const;

    struct Cost {
        std::size_t operations = 0, bytes = 0;
        std::size_t by_call = 0;  // blocks with a site that no stencil is there for
        double microseconds = 0;
    };
    struct Block;
    struct Made {
        std::shared_ptr<const Block> block;  // where its code lies
        std::vector<std::uint32_t> key;
        lean::native::Code code{};
        std::vector<std::uint32_t> by_call;  // blocks with a site that no stencil is there for
        std::unique_ptr<lean::IndexedProgram> indexed;
        Cost cost;
    };
    // For a script that can_print(); `key`: its key_of. The sites without a stencil are taken out of `sites`, since those
    // blocks run by a call. Valid as long as `sites` has it, or a copy of that. Null: there is no room for it.
    const Made* make(const lean::Compiled& script, Sites& sites, const std::vector<std::uint32_t>& key);

private:
    StencilCode* family(Block& block, bool indexed);

    const StencilSet* const stencils_;
    std::string why_not_, indexed_error_;
    std::vector<std::shared_ptr<Block>> blocks_;  // the last one is being filled
    const bool counted_;
    mutable std::mutex making_;  // one script at a time; what is made is never written again
    std::vector<std::shared_ptr<const Made>> made_;
};

}  // namespace reck2::blocks
