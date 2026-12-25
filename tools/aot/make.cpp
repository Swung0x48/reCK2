#include "make.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <format>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>

#include "../../src/classes/access.hpp"
#include "reck2/blocks/engine_table.hpp"
#include "reck2/lean/library.hpp"
#include "sha256.hpp"

namespace reck2::aot {

namespace {

namespace fs = std::filesystem;

#if defined(_WIN32)
constexpr std::string_view Prefix = "", Ending = ".dll", Object = ".obj";
#else
constexpr std::string_view Prefix = "lib", Object = ".o";
#if defined(__APPLE__)
constexpr std::string_view Ending = ".dylib";
#else
constexpr std::string_view Ending = ".so";
#endif
#endif

std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

bool write(const fs::path& file, const std::string& text) {
    return bool((std::ofstream(file, std::ios::binary) << text).flush());
}

std::string quoted(const fs::path& path) {
    return '"' + path.generic_string() + '"';
}

bool run(std::string command) {
#if defined(_WIN32)
    command = '"' + command + '"';  // cmd takes the outer quotes off
#endif
    return std::system(command.c_str()) == 0;
}

// The compiler with the kit's arguments and those `options` have beside them.
std::string compiler(const Making& making, std::string_view options) {
    return std::format("\"{}\" @\"{}\"{} ", making.compiler, RECK2_MODULE_KIT,
                       options.substr(std::string_view(blocks::module_options()).size()));
}

std::string compile(const fs::path& source, const fs::path& object) {
#if defined(_WIN32)
    return std::format("/c {} /Fo{}", quoted(source), quoted(object));
#else
    return std::format("-c {} -o {}", quoted(source), quoted(object));
#endif
}

struct Unit {
    fs::path source, object;
    std::string options;
    bool compiled = false;
};
struct Library {
    fs::path file;
    fs::path source;  // of its one unit that is no script; its other files lie beside it
    const lean::Head* head;
    std::vector<std::string> scripts;  // as library_cpp takes them
    std::vector<const Unit*> units;    // each once
    bool written = false, linked = false;

    fs::path beside(std::string_view ending) const { return fs::path(source).replace_extension(ending); }
};

// Its source, and the list of files to link.
bool write_source(const Library& library) {
    std::string files = quoted(library.source) + '\n';
    for (const Unit* const unit : library.units)
        files += quoted(unit->object) + '\n';
    return write(library.source, library_cpp(*library.head, library.scripts)) && write(library.beside(".rsp"), files);
}

bool link(const Making& making, const Library& library) {
    std::string command = compiler(making, library.head->options) + '@' + quoted(library.beside(".rsp"));
#if defined(_WIN32)
    command += std::format(" /Fe{} /Fo{} /link /NOIMPLIB /NOEXP", quoted(library.file), quoted(library.beside(Object)));
#else
    command += " -o " + quoted(library.file);
#endif
    return run(command);
}

// `work(item)` for each, `jobs` of them at a time.
template <typename T, typename F>
void side_by_side(unsigned jobs, std::vector<T>& items, const F& work) {
    std::atomic<std::size_t> next = 0;
    const auto some = [&] {
        for (std::size_t i = next++; i < items.size(); i = next++)
            work(items[i]);
    };
    std::vector<std::thread> workers;
    for (std::size_t j = 1; j < std::min<std::size_t>(jobs, items.size()); ++j)
        workers.emplace_back(some);
    some();
    for (std::thread& worker : workers)
        worker.join();
}

// A script's file has the digits of its key behind the last dash (blocks::print_script).
bool is_script(const fs::path& file) {
    const std::string stem = file.stem().string();
    return file.extension() == ".cpp" && stem.size() > 17 && stem[stem.size() - 17] == '-';
}

// Loads it; what it handed over, null if nothing.
const lean::native::Library* load(CKContext& context, const fs::path& library) {
    const auto& handed = own::Access::engine(&context).libraries;
    const std::size_t before = handed.size();
    CKGetPluginManager()->RegisterPlugin(const_cast<CKSTRING>(library.string().c_str()));
    return handed.size() > before ? handed.back().library : nullptr;
}

std::string write_manifest(const lean::native::Library& library, const fs::path& file) {
    if (library.format != lean::native::LibraryFormat)
        return "its table has another format";
    return write(file.string() + ".manifest", lean::manifest(library, sha256(read(file)))) ? "" : "its manifest cannot be written";
}

}  // namespace

std::string write_manifest(CKContext& context, const fs::path& library) {
    const lean::native::Library* const loaded = load(context, fs::absolute(library));
    return loaded ? write_manifest(*loaded, library) : "it is not loaded, or has no table of printed scripts";
}

int make_libraries(CKContext& context, const Making& making) {
    std::atomic<int> failed = 0;
    std::mutex saying;
    const auto say = [&](const std::string& what, const std::string& wrong, const std::string& how) {
        failed += !wrong.empty();
        const std::lock_guard one(saying);
        std::cout << std::format("{}: {}\n", what, wrong.empty() ? "made, " + how : "NOT made: " + wrong) << std::flush;
    };

    std::vector<std::unique_ptr<const lean::Head>> heads;
    std::map<std::pair<std::string, std::string>, Unit> units;  // by options and key
    std::vector<Library> libraries;
    for (const Making::Set& set : making.sets) {
        const fs::path printed = fs::absolute(set.printed), out = fs::absolute(set.libraries);
        const std::optional<lean::Head> head = lean::read_head(read(printed / "head.txt"));
        if (!head || head->engine != blocks::engine_name() || !head->options.starts_with(blocks::module_options())) {
            say(printed.generic_string(), head ? "it is printed for an engine of another build" : "it has no head of printed scripts", "");
            continue;
        }
        heads.push_back(std::make_unique<const lean::Head>(*head));
        std::error_code error;
        std::vector<fs::path> scripts;
        for (const fs::directory_entry& file : fs::directory_iterator(printed, error))
            if (is_script(file.path()))
                scripts.push_back(file.path());
        std::ranges::sort(scripts);
        fs::create_directories(out, error);
        const auto start = [&](const std::string& name) {
            const std::string file = std::format("{}{}", Prefix, name);
            libraries.push_back({out / (file + std::string(Ending)), printed / (file + ".library.cpp"), heads.back().get(), {}, {}});
        };
        if (!making.each && !scripts.empty())
            start("Assembly-" + making.of);
        for (const fs::path& script : scripts) {
            const std::string name = script.stem().string();
            if (making.each)
                start(name);
            const auto [unit, fresh] = units.try_emplace({head->options, name.substr(name.rfind('-') + 1)},
                                                         Unit{script, fs::path(script).replace_extension(Object), head->options});
            Library& library = libraries.back();
            library.scripts.push_back(name);
            if (std::ranges::find(library.units, &unit->second) == library.units.end())
                library.units.push_back(&unit->second);
        }
    }
    std::vector<Unit*> to_compile;
    for (auto& [key, unit] : units)
        to_compile.push_back(&unit);
    std::cout << std::format("{} libraries for the engine {}, {} scripts to compile\n", libraries.size(), blocks::engine_name(), units.size())
              << std::flush;

    side_by_side(making.jobs, to_compile, [&](Unit* unit) {
        const auto start = std::chrono::steady_clock::now();
        unit->compiled = run(compiler(making, unit->options) + compile(unit->source, unit->object));
        const std::chrono::duration<double> time = std::chrono::steady_clock::now() - start;
        say(unit->source.stem().string(), unit->compiled ? "" : "the compiler refused it", std::format("{:.1f} s", time.count()));
    });
    // On Windows a compiler inherits what is open here when it starts, and another then cannot read that file. So nothing
    // is written, and no library loaded, while some are at work.
    std::error_code error;
    for (Library& library : libraries) {
        fs::remove(library.file.string() + ".manifest", error);  // of the library that was there
        library.written = write_source(library);
    }
    side_by_side(making.jobs, libraries, [&](Library& library) {
        library.linked = library.written && std::ranges::all_of(library.units, &Unit::compiled) && link(making, library);
    });
    for (const Library& library : libraries) {
        for (const fs::path& file : {library.source, library.beside(".rsp"), library.beside(Object)})
            fs::remove(file, error);
        std::string wrong = "one of its scripts is not, or it does not link";
        if (library.linked) {
            const lean::native::Library* const loaded = load(context, library.file);
            wrong = loaded ? why_refused(*loaded, *library.head) : "it is not loaded, or hands over nothing";
            if (wrong.empty())
                wrong = write_manifest(*loaded, library.file);
        }
        say(library.file.filename().string(), wrong, std::format("{} scripts, {} different", library.scripts.size(), library.units.size()));
    }
    for (const Unit* const unit : to_compile)
        fs::remove(unit->object, error);
    return failed;
}

}  // namespace reck2::aot
