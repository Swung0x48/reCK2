#include "reck2/blocks/stitch.hpp"

#include <algorithm>
#include <chrono>
#include <string_view>
#include <utility>

#include "reck2/blocks/engine_table.hpp"
#include "stencil_code.hpp"

namespace reck2::blocks {

Stitcher::Stitcher(bool counted) : counted_(counted) {
    const StencilSet* const all = stencil_set();
    if (!all) {
        why_not_ = "there are no stencils for this system";
        return;
    }
    if (std::string_view(all->engine) != engine_name()) {
        why_not_ = "its stencils are those of another engine";
        return;
    }
    code_ = std::make_unique<StencilCode>(*all);
    const EngineTable table = engine_table();
    why_not_ = code_->open(&table);
}
Stitcher::~Stitcher() = default;

const Stitcher::Made* Stitcher::make(const lean::Compiled& script, Sites& sites, const std::vector<std::uint32_t>& key) {
    if (!why_not_.empty())
        return nullptr;
    const auto take_out = [&sites](const std::vector<std::uint32_t>& blocks) {
        for (const std::uint32_t block : blocks)
            sites.placement.sites.erase(block);
    };
    if (const auto at = std::ranges::find(made_, key, [](const auto& m) -> const auto& { return m->key; }); at != made_.end()) {
        take_out((*at)->by_call);
        return at->get();
    }
    const auto start = std::chrono::steady_clock::now();
    auto made = std::make_unique<Made>();
    made->key = key;
    made->by_call = without_stencil(script, sites.placement, *code_);
    take_out(made->by_call);
    const lean::Operations operations = operations_of(script, sites.placement, *code_, counted_);
    const lean::native::Function run = code_->stitch(operations, made->bytes);
    if (!run)
        return nullptr;
    made->operations = operations.list.size();
    made->code = {made->key, run, nullptr};
    made->microseconds = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
    return made_.emplace_back(std::move(made)).get();
}

}  // namespace reck2::blocks
