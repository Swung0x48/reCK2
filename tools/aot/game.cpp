#include "game.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <variant>

#include "CKAll.h"
#include "CKScriptProfile.h"

#include "bmmo_headless_plugin_registry.h"
#include "host_needs.h"
#include "null_managers.hpp"
#include "reck2/blocks/changes.hpp"
#include "reck2/blocks/runner.hpp"
#include "reck2/blocks/shelf.hpp"
#include "script_edits.h"

void reck2_all_kernels(std::vector<reck2::blocks::Kernel>& out);

namespace reck2::aot {

namespace {

namespace fs = std::filesystem;

constexpr const char* Composition = "base.cmo";
constexpr const char* Entities = "3D Entities";

void check(CKERROR result, const std::string& what) {
    if (result != CK_OK)
        throw std::runtime_error(std::format("{}: error {}", what, result));
}

void say(const std::string& line) { std::cerr << line << '\n'; }

void register_plugins() {
    CKPluginManager* const plugins = CKGetPluginManager();
    const auto add = [&](const char* name, auto... parts) {
        const CKERROR result = plugins->RegisterStaticPlugin(const_cast<CKSTRING>(name), parts...);
        if (result != CKERR_ALREADYPRESENT)
            check(result, std::string("plugin ") + name);
    };
    add("NullInput", nullptr, bmmo::sim::null_input_manager_plugin_info, nullptr, nullptr);
    add("NullSound", nullptr, bmmo::sim::null_sound_manager_plugin_info, nullptr, nullptr);
    for (const auto& p : bmmo::sim::kHeadlessStaticPlugins)
        add(p.name, p.get_info_count, p.get_info, p.get_reader, p.register_declarations);
}

CKContext& new_context(const fs::path& root) {
    CKContext* context = nullptr;
    check(CKCreateContext(&context, nullptr, 0, 0), "CKCreateContext");
    context->SetVirtoolsVersion(CK_VIRTOOLS_DEV, 0x2000043);
    const auto path = [&](int category, const fs::path& folder) {
        XString s(folder.string().c_str());
        context->GetPathManager()->AddPath(category, s);
    };
    path(DATA_PATH_IDX, root);
    path(DATA_PATH_IDX, root / Entities);
    path(BITMAP_PATH_IDX, root / "Textures");
    path(BITMAP_PATH_IDX, root);
    path(SOUND_PATH_IDX, root / "Sounds");
    path(SOUND_PATH_IDX, root);
    CKRECT rect{0, 0, 640, 480};
    CKRenderManager* const render = context->GetRenderManager();
    if (render->GetRenderDriverCount() > 0)
        render->CreateRenderContext(nullptr, 0, &rect, FALSE, 32);
    return *context;
}

void load_composition(CKContext& context, const std::string& file) {
    CKObjectArray* const objects = CreateCKObjectArray();
    CKFile* const reader = context.CreateCKFile();
    check(reader->OpenFile(const_cast<CKSTRING>(file.c_str()), CK_LOAD_DEFAULT), "open " + file);
    check(reader->LoadFileData(objects), "load " + file);
    context.DeleteCKFile(reader);
    DeleteCKObjectArray(objects);
    if (!context.GetCurrentLevel())
        throw std::runtime_error(file + " has no level");
}

// Into the level of the composition, as the block Object Load does it. The changes that are due after a file come where the
// player has them: when it is read, and before its objects are in the level.
void load(CKContext& context, const std::string& file, blocks::Changes& changes) {
    CKObjectArray* const objects = CreateCKObjectArray();
    context.SetAutomaticLoadMode(CKLOAD_OK, CKLOAD_OK, CKLOAD_USECURRENT, CKLOAD_USECURRENT);
    check(context.Load(const_cast<CKSTRING>(file.c_str()), objects,
                       static_cast<CK_LOAD_FLAGS>(CK_LOAD_DEFAULT | CK_LOAD_AUTOMATICMODE | CK_LOAD_AS_DYNAMIC_OBJECT)),
          "load " + file);
    if (const std::string refused = changes.file_loaded(context); !refused.empty())
        say(file + ": " + refused);

    std::vector<CKObject*> loaded;
    for (objects->Reset(); !objects->EndOfList(); objects->Next())
        if (CKObject* const o = objects->GetData(&context))
            loaded.push_back(o);
    DeleteCKObjectArray(objects);
    CKLevel* const level = context.GetCurrentLevel();
    const auto own_level = std::ranges::find_if(loaded, [](CKObject* o) { return CKIsChildClassOf(o, CKCID_LEVEL) != FALSE; });
    if (own_level != loaded.end()) {
        level->Merge(static_cast<CKLevel*>(*own_level), FALSE);
        return;
    }
    level->BeginAddSequence(TRUE);
    for (CKObject* const o : loaded)
        if (CKIsChildClassOf(o, CKCID_SCENE))
            level->AddScene(static_cast<CKScene*>(o));
        else
            level->AddObject(o);
    level->BeginAddSequence(FALSE);
}

// Every file the game can load, in an order that is the same on every system.
std::vector<fs::path> entities(const fs::path& root) {
    std::vector<fs::path> files;
    for (const fs::directory_entry& file : fs::recursive_directory_iterator(root / Entities)) {
        std::string ending = file.path().extension().string();
        std::ranges::transform(ending, ending.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (file.is_regular_file() && ending == ".nmo")
            files.push_back(file.path());
    }
    std::ranges::sort(files);
    return files;
}

void choose(blocks::Changes& changes, const std::vector<std::string>& edits) {
    std::vector<std::string> known;
    for (const blocks::Change& change : changes.rows())
        if (std::holds_alternative<blocks::Edit>(change.what))
            known.push_back(change.name);
    for (const std::string& edit : edits)
        if (std::ranges::find(known, edit) == known.end())
            throw std::runtime_error("no edit is called " + edit);
    for (const std::string& edit : known)
        changes.choose(edit, std::ranges::find(edits, edit) != edits.end());
}

// What an earlier run printed there.
void empty(const fs::path& folder) {
    fs::create_directories(folder);
    std::vector<fs::path> old;
    for (const fs::directory_entry& file : fs::directory_iterator(folder))
        if (file.path().extension() == ".cpp" || file.path().filename() == "head.txt" || file.path().filename() == "sites.txt")
            old.push_back(file.path());
    for (const fs::path& file : old)
        fs::remove(file);
}

// The calls are those of the player, in its order (hosts/own/0001-player.diff, headless_engine.cpp). The context is left as
// it is: the engine is not made for an end in the middle, and the program ends soon.
void print_scripts(const Game& game, unsigned needs, const fs::path& folder) {
    CKContext& context = new_context(game.root);
    CKScriptProfile profile;
    profile.PerBehavior = game.counted;
    if (game.counted)
        context.SetScriptProfile(&profile);  // which makes the runner one that counts

    blocks::Changes changes;
    script_edits::add(changes, say);
    if (game.edits)
        choose(changes, *game.edits);
    host_needs::declare(&context, needs, changes, say);
    std::vector<blocks::Kernel> kernels;
    reck2_all_kernels(kernels);
    const std::unique_ptr<blocks::GraphRunner> runner = blocks::make_runner(context, kernels, true);
    if (const std::string refused = runner->use_passes(changes); !refused.empty())
        throw std::runtime_error(refused);

    const std::string composition = (game.root / Composition).string();
    load_composition(context, composition);
    if (const std::string refused = changes.composition_loaded(context, composition); !refused.empty())
        say(refused);
    blocks::Shelf shelf(*runner, host_needs::text(needs), blocks::Shelf::Fallback::Interpret);
    shelf.print_to(folder);
    runner->prepare();
    for (const fs::path& file : entities(game.root)) {
        load(context, file.string(), changes);
        runner->prepare();
    }
    if (const std::string refused = changes.before_level(context); !refused.empty())
        throw std::runtime_error(refused);
    runner->prepare();
    for (const fs::path& map : game.maps) {
        load(context, map.string(), changes);
        runner->prepare();
    }

    for (const blocks::Shelf::Missing& m : shelf.not_printed()) {
        if (m.printable)
            throw std::runtime_error(m.script + " is not printed: " + m.why);
        std::cout << std::format("{}: {} is not printed and always runs interpreted: {}\n", host_needs::text(needs), m.script, m.why);
    }
    context.SetScriptProfile(nullptr);
}

}  // namespace

std::vector<Making::Set> print_game(const Game& game) {
    register_plugins();
    // The scripts name files from there, as the game's own player lies in it.
    fs::current_path(fs::is_directory(game.root / "Bin") ? game.root / "Bin" : game.root);
    std::vector<Making::Set> sets;
    for (const unsigned needs : game.needs) {
        const std::string name = host_needs::text(needs);
        sets.push_back({game.out / "printed" / name, game.out / name});
        empty(sets.back().printed);
        print_scripts(game, needs, sets.back().printed);
        const auto printed = std::ranges::count_if(fs::directory_iterator(sets.back().printed),
                                                   [](const fs::directory_entry& file) { return file.path().extension() == ".cpp"; });
        std::cout << std::format("{}: {} scripts printed\n", name, printed) << std::flush;
    }
    return sets;
}

}  // namespace reck2::aot
