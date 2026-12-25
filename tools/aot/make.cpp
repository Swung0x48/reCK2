#include "make.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <format>
#include <iostream>
#include <mutex>
#include <optional>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

#include "reck2/blocks/engine_table.hpp"
#include "reck2/lean/module.hpp"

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
    std::error_code error;
    fs::remove(object, error);
#endif
    return done;
}

struct Pending {
    fs::path file;
    std::string text;
};

// What was wrong with the pending script, else empty.
std::string make(const fs::path& out, const Pending& pending, const std::string& compiler) {
    const std::optional<lean::ModuleNeed> need = lean::read_manifest(pending.text);
    const std::string_view kit = blocks::module_options();
    if (!need)
        return "it is no manifest";
    if (!need->options.starts_with(kit))
        return "it is for an engine built with other options";
    const lean::ModuleFiles files = module_files(out, *need);
    if (files.pending != pending.file)
        return "it does not lie where its text says";
    if (!compile(compiler, std::string_view(need->options).substr(kit.size()), files))
        return "the compiler refused it";
    const blocks::EngineTable table = blocks::engine_table();
    if (const lean::LoadedModule loaded = load_module(files.binary, *need, &table); !loaded.module)
        return loaded.refused;
    std::error_code error;
    fs::rename(files.pending, files.manifest, error);  // the last step: a binary without a manifest is not looked at
    return error ? "its manifest cannot be written" : "";
}

}  // namespace

int compile_modules(const fs::path& out, const std::string& compiler, unsigned jobs) {
    const fs::path root = fs::absolute(out);
    // Read before the first compiler starts: on Windows one started meanwhile would inherit the open file, and its last
    // name could not be given to it before that compiler ends.
    std::vector<Pending> pending;
    std::error_code error;
    for (fs::recursive_directory_iterator file(root / blocks::engine_name(), error); file != fs::recursive_directory_iterator();
         file.increment(error))
        if (file->path().extension() == ".pending")
            pending.push_back({file->path(), lean::read_text(file->path())});
    std::ranges::sort(pending, {}, &Pending::file);
    std::cout << std::format("{} printed scripts to compile for the engine {}\n", pending.size(), blocks::engine_name()) << std::flush;

    std::atomic<std::size_t> next = 0;
    std::atomic<int> failed = 0;
    std::mutex saying;
    const auto work = [&] {
        for (std::size_t i = next++; i < pending.size(); i = next++) {
            const auto start = std::chrono::steady_clock::now();
            const std::string wrong = make(root, pending[i], compiler);
            const std::chrono::duration<double> time = std::chrono::steady_clock::now() - start;
            failed += !wrong.empty();
            const std::string name = (pending[i].file.parent_path().filename() / pending[i].file.stem()).generic_string();
            const std::lock_guard one(saying);
            std::cout << std::format("{}: {}, {:.1f} s\n", name, wrong.empty() ? "made" : "NOT made: " + wrong, time.count()) << std::flush;
        }
    };
    std::vector<std::thread> workers;
    for (std::size_t j = 1; j < std::min<std::size_t>(jobs, pending.size()); ++j)
        workers.emplace_back(work);
    work();
    for (std::thread& worker : workers)
        worker.join();
    return failed;
}

}  // namespace reck2::aot
