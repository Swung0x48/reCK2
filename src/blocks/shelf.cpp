#include "reck2/blocks/shelf.hpp"

#include <algorithm>
#include <exception>
#include <format>
#include <fstream>
#include <sstream>
#include <system_error>
#include <utility>

#include "../classes/access.hpp"
#include "reck2/blocks/engine_table.hpp"
#include "reck2/lean/print_cpp.hpp"

namespace reck2::blocks {

namespace {

namespace fs = std::filesystem;

// Behind the options of every library.
#if defined(_MSC_VER)
constexpr const char* Counted = " /FIreck2/blocks/counted.hpp";
#else
constexpr const char* Counted = " -include reck2/blocks/counted.hpp";
#endif

// Beside the printed scripts: what they were printed for.
constexpr const char* HeadFile = "head.txt";

// As CK takes a path; empty if the system's code page does not have its name.
std::string ck_path(const fs::path& path) {
    try {
        return path.string();
    } catch (const std::system_error&) {
        return {};
    }
}

}  // namespace

lean::Head head_of(std::string needs, bool counted) {
    return {engine_name(), std::string(module_options()) + (counted ? Counted : ""), std::move(needs)};
}

std::string print_script(const fs::path& folder, const lean::Head& head, const std::string& name, const GraphRunner::Instance& script,
                         const Sites& sites) {
    const std::string printed = lean::printed_name(name);
    const std::string text = print_cpp(printed, *script.compiled, sites.placement);
    if (text.empty())
        return "it has a graph that cannot be printed";
    std::error_code error;
    fs::create_directories(folder, error);
    const std::string wanted = head_text(head);
    std::stringstream there;
    there << std::ifstream(folder / HeadFile, std::ios::binary).rdbuf();
    if (there.str().empty() && !(std::ofstream(folder / HeadFile, std::ios::binary) << wanted).flush())
        return "its folder cannot be written";
    if (!there.str().empty() && there.str() != wanted)
        return "its folder holds scripts printed for another engine, other options or other needs";
    const std::string file = printed + '-' + lean::key_digits(key_of(*script.compiled, sites.placement)) + ".cpp";
    return (std::ofstream(folder / file, std::ios::binary) << text).flush() ? "" : "its file cannot be written";
}

Shelf::Shelf(CKContext& context, GraphRunner& runner, std::string needs, Refuse refuse)
    : engine_(own::Access::engine(&context)), head_(head_of(std::move(needs), runner.counted())), refuse_(std::move(refuse)) {
    runner.use_printed([this](const GraphRunner::Instance& script, const Sites& sites, const std::string& name) { return find(script, sites, name); },
                       [this] { asked(); });
}

void Shelf::add(const fs::path& folder) {
    std::error_code error;
    std::vector<std::string> files;
    for (fs::directory_iterator file(folder, error); file != fs::directory_iterator(); file.increment(error))
        if (const std::string path = ck_path(file->path()); path.empty())
            libraries_.push_back({ck_path(folder), 0, "it has a file whose name the system's code page does not have"});
        else if (CKPluginManager::IsPluginLibraryFileName(path.c_str()))
            files.push_back(path);
    if (error)
        libraries_.push_back({ck_path(folder), 0, "the folder cannot be read"});
    std::ranges::sort(files);  // of two that are alike the first stays, on every system the same one
    for (const std::string& path : files) {
        const std::size_t before = engine_.libraries.size();
        const CKERROR result = CKGetPluginManager()->RegisterPlugin(const_cast<CKSTRING>(path.c_str()));
        if (result == CKERR_ALREADYPRESENT)
            continue;  // it was there when the context was made, and has handed over its table then
        if (result != CK_OK)
            libraries_.push_back({path, 0, "the system does not load it, or it is no plugin"});
        else if (engine_.libraries.size() == before)
            libraries_.push_back({path, 0, "it has no table of printed scripts"});
    }
    take();
}

void Shelf::take() {
    if (taken_ == engine_.libraries.size())
        return;
    const EngineTable table = engine_table();
    for (; taken_ < engine_.libraries.size(); ++taken_) {
        const auto& [library, file] = engine_.libraries[taken_];
        const std::string refused = why_refused(*library, head_);
        if (refused.empty()) {
            library->take_engine(&table);
            for (const lean::native::Row& row : library->rows)
                row.code->prepare();
            scripts_.add(*library);
        }
        libraries_.push_back({file, library->format == lean::native::LibraryFormat ? library->rows.size() : 0, refused});
    }
}

const lean::native::Code* Shelf::find(const GraphRunner::Instance& script, const Sites& sites, const std::string& name) {
    take();
    std::vector<std::uint32_t> key = key_of(*script.compiled, sites.placement);
    const lean::native::Code* const code = scripts_.find(key);
    const bool first = (!code || !prints_.empty()) && noted_.emplace(name, std::move(key)).second;
    if (!prints_.empty() && first)
        if (const std::string wrong = print_script(prints_, head_, name, script, sites); !wrong.empty())
            not_printed_.push_back({name, can_print(*script.compiled), wrong});
    if (code)
        return code;
    const bool printable = can_print(*script.compiled);
    wanting_ |= printable;
    if (first) {
        const std::size_t others = scripts_.called(lean::printed_name(name));
        missing_.push_back({name, printable, !printable ? "a graph of it cannot be printed"
                                             : others == 0 ? "no library has a script of its name or structure"
                                                           : std::format("no library has its structure; of its name there are {} others", others)});
    }
    return nullptr;
}

void Shelf::asked() {
    if (!std::exchange(wanting_, false) || !refuse_)
        return;
    refuse_(*this);
    std::terminate();  // it promised not to return
}

}  // namespace reck2::blocks
