#pragma once

// Machine code of a script (lean::Operations) from the stencils of this system, in memory of its own. It knows nothing of the
// engine but its table of functions, and without that it still has all stencils but those of sites.

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "code_frames.hpp"
#include "code_memory.hpp"
#include "reck2/blocks/stencil_set.hpp"
#include "reck2/lean/native.hpp"
#include "reck2/lean/stencils.hpp"

namespace reck2::blocks {

class StencilCode final : public lean::FormSet {
public:
    explicit StencilCode(const StencilSet& set, const StencilCode* compact = nullptr)
        : all_(set), indexed_(compact != nullptr), memory_(compact ? compact->memory_ : std::make_shared<CodeMemory>()) {}

    // Before all else; gives what is wrong, else nothing. `engine`: the table of the engine whose sites the set has (engine_table.hpp);
    // null: none is here, and no site is found.
    std::string open(const void* engine);
    std::optional<std::uint32_t> find(std::span<const std::uint32_t> words) const override;
    std::optional<std::uint32_t> large() const override { return large_; }  // asked for every operation of a script
    // It is written, then run, and stays as it is until `clear` or the end of this object: whoever still has it may still be in
    // it. Null: there is no room.
    lean::native::Function stitch(const lean::Operations& script, std::size_t& bytes);
    void clear();  // of all scripts. Nothing else is in the memory

private:
    bool finish(std::byte* code, std::size_t bytes, std::size_t table, bool reached);

    const StencilSet& all_;
    const bool indexed_;
    std::shared_ptr<CodeMemory> memory_;
    std::deque<KnownFrames> frames_;  // gone before the memory is
    std::byte* support_ = nullptr;
    std::size_t support_bytes_ = 0;
    std::map<std::vector<std::uint32_t>, std::uint32_t> forms_;  // by words: the stencil
    std::optional<std::uint32_t> large_;  // where large_stencils() begin in the set
};

}  // namespace reck2::blocks
