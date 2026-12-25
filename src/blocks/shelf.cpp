#include "reck2/blocks/shelf.hpp"

#include <cstdio>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "reck2/blocks/engine_table.hpp"

namespace reck2::blocks {

namespace {

// Behind the options of every module.
#if defined(_MSC_VER)
constexpr const char* Counted = " /FIreck2/blocks/counted.hpp";
#else
constexpr const char* Counted = " -include reck2/blocks/counted.hpp";
#endif

}  // namespace

lean::ModuleNeed need_of(const GraphRunner::Instance& script, const Sites& sites, const std::string& host, const std::string& name,
                         bool counted) {
    return {engine_name(), std::string(module_options()) + (counted ? Counted : ""), host, lean::module_name(name),
            key_of(*script.compiled, sites.placement)};
}

GraphRunner::FindPrinted shelf(std::filesystem::path root, std::string host) {
    return [root = std::move(root), host = std::move(host), table = std::make_shared<const EngineTable>(engine_table()),
            said = std::set<std::pair<std::string, std::vector<std::uint32_t>>>()](
               const GraphRunner::Instance& script, const Sites& sites, const std::string& name, bool counted) mutable {
        const lean::ModuleNeed need = need_of(script, sites, host, name, counted);
        const lean::LoadedModule loaded = load_module(root, need, table.get());
        if (!loaded.refused.empty() && said.emplace(name, need.key).second)
            std::fputs(loaded.refused.c_str(), stderr);
        return loaded.module;
    };
}

}  // namespace reck2::blocks
