#include "make.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <format>
#include <iostream>
#include <map>
#include <mutex>
#include <optional>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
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
    lean::ModuleNeed need;
    lean::ModuleFiles files;

    std::string name() const { return (file.parent_path().filename() / file.stem()).generic_string(); }
};

// Reads the file; gives what is wrong with it, else empty.
std::string read(const fs::path& out, Pending& pending) {
    const std::optional<lean::ModuleNeed> need = lean::read_manifest(lean::read_text(pending.file));
    if (!need)
        return "it is no manifest";
    if (!need->options.starts_with(blocks::module_options()))
        return "it is for an engine built with other options";
    pending.need = *need;
    pending.files = module_files(out, *need);
    return pending.files.pending == pending.file ? "" : "it does not lie where its text says";
}

// Gives the script its module, whose binary is the compiled one; what was wrong, else empty.
std::string finish(const Pending& pending, const fs::path& compiled) {
    std::error_code error;
    if (pending.files.binary != compiled && !fs::copy_file(compiled, pending.files.binary, fs::copy_options::overwrite_existing, error))
        return "its binary cannot be written";
    const blocks::EngineTable table = blocks::engine_table();
    if (const lean::LoadedModule loaded = load_module(pending.files.binary, pending.need, &table); !loaded.module)
        return loaded.refused;
    fs::rename(pending.files.pending, pending.files.manifest, error);  // the last step: a binary without a manifest is not looked at
    return error ? "its manifest cannot be written" : "";
}

}  // namespace

int compile_modules(const fs::path& out, const std::string& compiler, unsigned jobs) {
    const fs::path root = fs::absolute(out);
    std::vector<Pending> pending;
    std::error_code error;
    for (fs::recursive_directory_iterator file(root / blocks::engine_name(), error); file != fs::recursive_directory_iterator();
         file.increment(error))
        if (file->path().extension() == ".pending")
            pending.push_back({file->path(), {}, {}});
    std::ranges::sort(pending, {}, &Pending::file);

    std::atomic<int> failed = 0;
    std::mutex saying;
    const auto say = [&](const Pending& script, const std::string& wrong, const std::string& how) {
        failed += !wrong.empty();
        const std::lock_guard one(saying);
        std::cout << std::format("{}: {}\n", script.name(), wrong.empty() ? "made, " + how : "NOT made: " + wrong) << std::flush;
    };
    // Those of one text and the same options are one compilation: a script that several hosts or tiers have alike. All is read
    // before the first compiler starts: on Windows one started meanwhile would inherit the open file, and its last name could
    // not be given to it before that compiler ends.
    std::map<std::pair<std::string, std::string>, std::vector<const Pending*>> alike;
    for (Pending& script : pending)
        if (const std::string wrong = read(root, script); !wrong.empty())
            say(script, wrong, "");
        else
            alike[{script.need.options, lean::read_text(script.files.source)}].push_back(&script);
    std::vector<std::vector<const Pending*>> units;
    for (auto& [text, scripts] : alike)
        units.push_back(std::move(scripts));
    std::cout << std::format("{} printed scripts for the engine {}, {} to compile\n", pending.size(), blocks::engine_name(), units.size())
              << std::flush;

    std::atomic<std::size_t> next = 0;
    const auto work = [&] {
        for (std::size_t i = next++; i < units.size(); i = next++) {
            const auto start = std::chrono::steady_clock::now();
            const Pending& first = *units[i].front();
            const std::string_view more = std::string_view(first.need.options).substr(std::string_view(blocks::module_options()).size());
            const bool compiled = compile(compiler, more, first.files);
            const std::chrono::duration<double> time = std::chrono::steady_clock::now() - start;
            for (const Pending* const script : units[i])
                say(*script, compiled ? finish(*script, first.files.binary) : "the compiler refused it",
                    script == &first ? std::format("{:.1f} s", time.count()) : "the text is that of " + first.name());
        }
    };
    std::vector<std::thread> workers;
    for (std::size_t j = 1; j < std::min<std::size_t>(jobs, units.size()); ++j)
        workers.emplace_back(work);
    work();
    for (std::thread& worker : workers)
        worker.join();
    return failed;
}

}  // namespace reck2::aot
