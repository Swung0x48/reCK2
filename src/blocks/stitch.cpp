#include "reck2/blocks/stitch.hpp"

#include <algorithm>
#include <chrono>
#include <format>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include "VxMath.h"
#include "reck2/blocks/engine_table.hpp"
#include "reck2/blocks/stencil_set.hpp"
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

// The words of StencilSet::features (FEATURES in tools/stencils/make.py).
struct Feature {
    std::string_view name;
    std::uint32_t extension;
};
constexpr Feature Features[] = {
    {"sse3", ISEX_SSE3},     {"ssse3", ISEX_SSSE3},   {"sse4.1", ISEX_SSE41}, {"sse4.2", ISEX_SSE42},
    {"popcnt", ISEX_POPCNT}, {"avx", ISEX_AVX},       {"avx2", ISEX_AVX2},
};

}  // namespace

std::string missing_features(const char* features, std::uint32_t extensions) {
    std::string missing;
    std::istringstream words(features);
    for (std::string word; words >> word;) {
        const auto* const row = std::ranges::find(Features, word, &Feature::name);
        if (row == std::end(Features) || !(extensions & row->extension))
            missing += (missing.empty() ? "" : " ") + word;
    }
    return missing;
}

static std::string open_set(const StencilSet* stencils, std::unique_ptr<StencilCode>& code, const StencilCode* compact = nullptr) {
    if (!stencils)
        return "there are no stencils for this system";
    if (std::string_view(stencils->engine) != engine_name())
        return std::format("its stencils are those of another engine, {}", stencils->engine);
    if (const std::string theirs = stencils->options, ours = module_options(); theirs != ours)
        return std::format("its stencils were made for other compile options; only theirs:{}; only this engine's:{}", only_in(theirs, ours),
                           only_in(ours, theirs));
    if (const std::string missing = missing_features(stencils->features, GetInstructionSetExtensions()); !missing.empty())
        return std::format("its stencils need what this processor does not have: {}", missing);
    auto family = std::make_unique<StencilCode>(*stencils, compact);
    const EngineTable table = engine_table();
    if (auto error = family->open(&table); !error.empty())
        return error;
    code = std::move(family);
    return {};
}

Stitcher::Stitcher(const StencilSet* stencils, bool counted) : counted_(counted) {
    why_not_ = open_set(stencils, code_);
}
Stitcher::~Stitcher() = default;

std::shared_ptr<Stitcher> Stitcher::shared(const StencilSet* stencils, const lean::Head& head, bool counted) {
    struct Kept {
        const StencilSet* stencils;
        lean::Head head;
        std::weak_ptr<Stitcher> stitcher;
    };
    static std::mutex guard;
    static std::vector<Kept> kept;
    const std::lock_guard lock(guard);
    std::erase_if(kept, [](const Kept& k) { return k.stitcher.expired(); });
    for (const Kept& k : kept)
        if (k.stencils == stencils && k.head == head)
            if (auto stitcher = k.stitcher.lock())
                return stitcher;
    auto stitcher = std::make_shared<Stitcher>(stencils, counted);
    kept.push_back({stencils, head, stitcher});
    return stitcher;
}

const Stitcher::Made* Stitcher::make(const lean::Compiled& script, Sites& sites, const std::vector<std::uint32_t>& key) try {
    if (!why_not_.empty() || sites.refs.size() > INT32_MAX / sizeof(void*))
        return nullptr;
    const std::lock_guard lock(making_);
    const auto take_out = [&sites](const Made& made) {
        for (const std::uint32_t block : made.by_call)
            sites.placement.sites.erase(block);
    };
    if (const auto at = std::ranges::find(made_, key, [](const auto& m) -> const auto& { return m->key; }); at != made_.end()) {
        take_out(**at);
        sites.stitched = (*at)->indexed.get();
        return at->get();
    }
    const auto start = std::chrono::steady_clock::now();
    auto made = std::make_unique<Made>();
    made->key = key;
    if (sites.regions) {
        if (!indexed_ && indexed_error_.empty())
            indexed_error_ = open_set(indexed::stencil_set(), indexed_, code_.get());
        if (!indexed_error_.empty())
            return nullptr;
        made->indexed = std::make_unique<lean::IndexedProgram>();
    }
    StencilCode& family = sites.regions ? *indexed_ : *code_;
    made->by_call = without_stencil(script, sites.placement, family);
    take_out(*made);
    const auto operations = sites.regions ? indexed_operations(script, sites.placement, family, counted_, *made->indexed)
                                          : operations_of(script, sites.placement, family, counted_);
    const lean::native::Function run = family.stitch(operations, made->bytes);
    if (!run)
        return nullptr;
    made->operations = operations.list.size();
    made->code = {made->key, run, nullptr};
    made->microseconds = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
    const Made* published = made_.emplace_back(std::move(made)).get();
    sites.stitched = published->indexed.get();
    return published;
} catch (const std::bad_alloc&) {
    return nullptr;
} catch (const std::length_error&) {
    return nullptr;
}

}  // namespace reck2::blocks
