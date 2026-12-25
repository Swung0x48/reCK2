#include "reck2/blocks/shelf.hpp"

#include <cstdio>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "reck2/blocks/engine_table.hpp"
#include "reck2/lean/print_cpp.hpp"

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

GraphRunner::FindPrinted shelf(const std::vector<std::filesystem::path>& roots, const std::string& host) {
    const EngineTable table = engine_table();  // a module copies it
    const auto modules = std::make_shared<lean::Modules>(engine_name(), module_options(), host);
    for (const std::filesystem::path& root : roots)
        modules->add(root, &table);
    if (modules->empty()) {
        std::fprintf(stderr, "reCK2: no printed code for %s/%s: every script runs interpreted\n", engine_name(), host.c_str());
        return {};
    }
    return [modules, host, said = std::set<std::pair<std::string, std::vector<std::uint32_t>>>()](
               const GraphRunner::Instance& script, const Sites& sites, const std::string& name, bool counted) mutable {
        const lean::ModuleNeed need = need_of(script, sites, host, name, counted);
        std::shared_ptr<const lean::native::Module> module = modules->find(need);
        if (module || !said.emplace(name, need.key).second)
            return module;
        // Once for each structure of a name that is refused; where there is nothing of the name, once for the name.
        const std::string refused = modules->why_not(need);
        if (!refused.empty() || said.emplace(name, std::vector<std::uint32_t>()).second)
            std::fprintf(stderr, "reCK2: the script \"%s\" has no printed code and runs interpreted%s%s", name.c_str(),
                         refused.empty() ? "\n" : ":\n", refused.c_str());
        return module;
    };
}

std::string print_module(const std::filesystem::path& root, const lean::ModuleNeed& need, const GraphRunner::Instance& script,
                         const Sites& sites) {
    std::error_code error;
    const lean::ModuleFiles files = module_files(std::filesystem::absolute(root, error), need);
    if (std::filesystem::exists(files.manifest, error))
        return {};  // one that is only printed is printed again: it may have been cut short
    const std::string text = print_cpp(need.script, *script.compiled, sites.placement);
    if (text.empty())
        return "it has a graph that cannot be printed";
    std::filesystem::create_directories(files.source.parent_path(), error);
    // The manifest last: a source without one is not looked at.
    for (const auto& [file, content] : {std::pair(files.source, text), std::pair(files.pending, manifest(need))})
        if (!(std::ofstream(file, std::ios::binary) << content).flush())
            return "its folder cannot be written";
    return {};
}

GraphRunner::FindPrinted printing(std::filesystem::path root, std::string host, GraphRunner::FindPrinted find) {
    return [root = std::move(root), host = std::move(host), find = std::move(find), seen = std::set<std::vector<std::uint32_t>>()](
               const GraphRunner::Instance& script, const Sites& sites, const std::string& name, bool counted) mutable {
        const lean::ModuleNeed need = need_of(script, sites, host, name, counted);
        if (seen.insert(need.key).second)
            if (const std::string wrong = print_module(root, need, script, sites); !wrong.empty())
                std::fprintf(stderr, "reCK2: the script \"%s\" is not printed: %s\n", name.c_str(), wrong.c_str());
        return find ? find(script, sites, name, counted) : nullptr;
    };
}

}  // namespace reck2::blocks
