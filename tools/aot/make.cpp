#include "make.hpp"

#include <cstdlib>
#include <format>
#include <fstream>
#include <stdexcept>
#include <string_view>

#include "reck2/blocks/engine_table.hpp"
#include "reck2/lean/print_cpp.hpp"

namespace reck2::aot {

namespace {

namespace fs = std::filesystem;

// `more`: options beside those of the kit.
bool compile(const std::string& compiler, std::string_view more, const lean::ModuleFiles& files) {
    const auto quoted = [](const fs::path& p) { return '"' + p.string() + '"'; };
    std::string command = std::format("\"{}\" @\"{}\" {} {} ", compiler, RECK2_MODULE_KIT, more, quoted(files.source));
#if defined(_WIN32)
    const fs::path object = fs::path(files.binary).replace_extension(".obj");
    command += std::format("/Fe{} /Fo{} /link /NOIMPLIB /NOEXP", quoted(files.binary), quoted(object));
    command = '"' + command + '"';  // cmd takes the outer quotes off
#else
    command += "-o " + quoted(files.binary);
#endif
    const bool done = std::system(command.c_str()) == 0;
#if defined(_WIN32)
    fs::remove(object);
#endif
    return done;
}

}  // namespace

lean::ModuleFiles make_module(const fs::path& out, const lean::ModuleNeed& need, const Instance& script, const blocks::Sites& sites,
                              const std::string& compiler) {
    const std::string text = print_cpp(need.script, *script.compiled, sites.placement);
    if (text.empty())
        throw std::runtime_error(need.script + " has a graph that cannot be printed");

    // The manifest last: a binary without one is not looked at.
    const lean::ModuleFiles files = module_files(fs::absolute(out), need);
    fs::create_directories(files.source.parent_path());
    fs::remove(files.manifest);
    std::ofstream(files.source, std::ios::binary) << text;
    const std::string_view kit = blocks::module_options();
    if (!compile(compiler, std::string_view(need.options).substr(kit.size()), files))
        throw std::runtime_error("the compiler refused " + files.source.string());
    std::ofstream(files.manifest, std::ios::binary) << manifest(need);

    const blocks::EngineTable table = blocks::engine_table();
    if (const lean::LoadedModule loaded = load_module(out, need, &table); !loaded.module)
        throw std::runtime_error(loaded.refused.empty() ? "no module was written" : loaded.refused);
    return files;
}

}  // namespace reck2::aot
