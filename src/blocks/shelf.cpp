#include "reck2/blocks/shelf.hpp"

#include <algorithm>
#include <format>
#include <fstream>
#include <mutex>
#include <sstream>
#include <system_error>
#include <utility>

#include "reck2/blocks/engine_table.hpp"
#include "reck2/lean/print_cpp.hpp"
#include "reck2/lean/regions.hpp"
#include "reck2/lean/stencils.hpp"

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

lean::Head head_of(std::string needs, bool counted, const Changes* changes) {
    lean::Head head{engine_name(), std::string(module_options()) + (counted ? Counted : ""), std::move(needs)};
    if (changes) {
        head.edits = changes->edits();
        head.passes = changes->passes();
    }
    return head;
}

std::string print_script(const fs::path& folder, const lean::Head& head, const std::string& name, const GraphRunner::Instance& script,
                         const Sites& sites) {
    const std::string printed = lean::printed_name(name);
    const std::string text = sites.regions ? print_regions(*script.compiled, sites.placement)
                                           : print_cpp(printed, *script.compiled, sites.placement);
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
        return "its folder holds scripts printed for another engine, other options, other needs or other changes of the scripts";
    const auto key = library_key(*script.compiled, sites.placement, sites.regions);
    const std::string file = printed + '-' + lean::key_digits(key) + ".cpp";
    return (std::ofstream(folder / file, std::ios::binary) << text).flush() ? "" : "its file cannot be written";
}

const lean::native::Library* load_library(const std::string& file, std::string& wrong) {
    // CK's list of plugins is the process's, and worlds that start together all bring their libraries to it.
    static std::mutex plugin_list;
    const std::lock_guard lock(plugin_list);
    CKPluginManager& plugins = *CKGetPluginManager();
    const CKSTRING path = const_cast<CKSTRING>(file.c_str());
    if (const CKERROR result = plugins.RegisterPlugin(path); result != CK_OK && result != CKERR_ALREADYPRESENT) {
        wrong = "the system does not load it, or it is no plugin";
        return nullptr;
    }
    const auto library = reinterpret_cast<lean::native::GetLibrary>(
        plugins.GetPluginDllInfo(path)->GetFunctionPtr(const_cast<CKSTRING>(lean::native::LibraryFunction)));
    return library ? library() : nullptr;
}

Shelf::Shelf(GraphRunner& runner, std::string needs, Fallback fallback, const StencilSet* stencils)
    : runner_(runner), head_(head_of(std::move(needs), runner.counted(), runner.changes())), fallback_(fallback), stencils_(stencils) {
    runner.use_printed([this](const GraphRunner::Instance& script, Sites& sites, const std::string& name) { return find(script, sites, name); },
                       [this] { std::erase_if(missing_, [](const Missing& m) { return m.waits; }); });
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
    for (const std::string& file : files) {
        std::string wrong;
        if (const lean::native::Library* const library = load_library(file, wrong))
            add(*library, file);
        else if (!wrong.empty())
            libraries_.push_back({file, 0, wrong});
    }
}

void Shelf::add(const lean::native::Library& library, std::string name) {
    const std::string refused = why_refused(library, head_);
    if (refused.empty()) {
        const EngineTable table = engine_table();
        library.take_engine(library, &table);
        scripts_.add(library);
        for (const Missing& m : missing_)
            if (scripts_.find(m.key))
                for (const program::BehaviorId script : m.scripts)
                    runner_.wait(script);
    }
    libraries_.push_back({std::move(name), library.format == lean::native::LibraryFormat ? library.rows.size() : 0, refused});
}

void Shelf::choose(Fallback fallback) {
    for (Missing& m : missing_)
        if (std::exchange(m.waits, false))
            m.runs = fallback;
}

void Shelf::note_sites(const GraphRunner::Instance& script, const Sites& sites) {
    const std::size_t before = sites_.size();
    for (const lean::Body& body : script.compiled->code().bodies)
        for (std::uint32_t n = 0; n < body.children.size(); ++n)
            if (const lean::SiteShape* const shape = sites.placement.site(body.children[n].behavior)) {
                std::vector<std::int32_t> values;
                sites_.insert(form_line(site_form(script.compiled->source, body.children[n], n, *shape, values)));
            }
    if (sites_.size() == before)
        return;
    std::ofstream file(prints_ / "sites.txt", std::ios::binary);
    for (const std::string& line : sites_)
        file << line << '\n';
}

const lean::native::Code* Shelf::stitched(Missing& missing, const GraphRunner::Instance& script, Sites& sites) {
    if (!stitcher_) {
        stitcher_ = Stitcher::shared(stencils_, head_, runner_.counted());
        if (stencils_ && stencils_ != stencil_set() && !stitcher_->why_not().empty()) {
            stencils_refused_ = stitcher_->why_not();
            stitcher_ = Stitcher::shared(stencil_set(), head_, runner_.counted());
        }
    }
    if (const Stitcher::Made* const made = stitcher_->make(*script.compiled, sites, missing.key)) {
        missing.stitched = made->cost;
        return &made->code;
    }
    missing.stitched.reset();
    const std::string why = stitcher_->why_not(sites.regions);
    missing.not_stitched = why.empty() ? "there is no room for more code" : why;
    return nullptr;
}

const lean::native::Code* Shelf::find(const GraphRunner::Instance& script, Sites& sites, const std::string& name) {
    std::vector<std::uint32_t> key = library_key(*script.compiled, sites.placement, sites.regions);
    const auto printable = [&] { return sites.regions ? can_print_regions(*script.compiled) : can_print(*script.compiled); };
    if (!prints_.empty() && printed_.emplace(name, key).second) {
        if (const std::string wrong = print_script(prints_, head_, name, script, sites); !wrong.empty())
            not_printed_.push_back({name, key, printable(), wrong, {}});
        else if (!sites.regions)
            note_sites(script, sites);
    }
    const lean::native::Code* const code = scripts_.find(key);
    // One without an instance is gone, or was edited and is about to be asked for.
    const program::BehaviorId id = script.records.behaviors[0]->id;
    for (Missing& m : missing_)
        std::erase_if(m.scripts, [&](program::BehaviorId s) { return s == id || !runner_.driver().instance(s); });
    auto noted = std::ranges::find_if(missing_, [&](const Missing& m) { return m.script == name && m.key == key; });
    if (code) {
        if (noted != missing_.end())
            missing_.erase(noted);
        return code;
    }
    // An empty root needs no library. Let the interpreter finish its Execute as usual, including its flags and ports.
    const lean::Source::Behavior& root = script.compiled->source.behaviors.front();
    if (root.graph && root.children.empty() && root.links.empty() && root.subs.empty())
        return nullptr;
    if (noted == missing_.end()) {
        const bool eligible = printable();
        std::optional<Fallback> runs = eligible ? fallback_ : Fallback::Interpret;
        if (runs == Fallback::Ask)
            runs.reset();
        noted = missing_.insert(noted, {name, std::move(key), eligible, "a graph of it cannot be printed", runs});
    }
    if (noted->printable) {
        const std::size_t others = scripts_.called(lean::printed_name(name));
        noted->why = others == 0 ? "no library has a script of its name or structure"
                                 : std::format("no library has its structure; of its name there are {} others", others);
    }
    noted->scripts.push_back(id);
    noted->waits = !noted->runs;
    if (noted->waits)
        runner_.wait(id);
    return noted->runs == Fallback::Stitch ? stitched(*noted, script, sites) : nullptr;
}

}  // namespace reck2::blocks
