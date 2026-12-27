#include "reck2/blocks/stitch.hpp"

#include <algorithm>
#include <chrono>
#include <format>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

#include "reck2/blocks/engine_table.hpp"
#include "stencil_code.hpp"

namespace reck2::blocks {
namespace {

// The options in `all` that are not in `others`, each with a space before it.
std::string only_in(const std::string& all, const std::string& others) {
    std::string only;
    std::istringstream words(all);
    for (std::string word; words >> word;)
        if ((' ' + others + ' ').find(' ' + word + ' ') == std::string::npos)
            only += ' ' + word;
    return only.empty() ? " none" : only;
}

}  // namespace

Stitcher::Stitcher(const StencilSet* stencils, bool counted) : counted_(counted) {
    if (!stencils) {
        why_not_ = "there are no stencils for this system";
        return;
    }
    if (std::string_view(stencils->engine) != engine_name()) {
        why_not_ = std::format("its stencils are those of another engine, {}", stencils->engine);
        return;
    }
    if (const std::string theirs = stencils->options, ours = module_options(); theirs != ours) {
        why_not_ = std::format("its stencils were made for other compile options; only theirs:{}; only this engine's:{}", only_in(theirs, ours),
                               only_in(ours, theirs));
        return;
    }
    code_ = std::make_unique<StencilCode>(*stencils);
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
