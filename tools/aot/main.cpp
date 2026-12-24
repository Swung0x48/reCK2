// Makes a module of one script of the game (docs/spec/native-code.md section 4).
//
//   reck2_aot [--counted] ROOT OUT HOST COMPILER SCRIPT FILE...
//
// ROOT: the game's folder. OUT: the folder of modules (lean/module.hpp), HOST: its second level, for whom the module is.
// COMPILER: as the system finds it; its arguments come from this build's kit (reck2_module_kit), so it is one that takes
// those: MSVC's on Windows, GCC or Clang elsewhere. SCRIPT: the script's name. FILE...: the composition (base.cmo), then
// what the game loads into its level before the script is there, named from ROOT. --counted: a module of the same text that
// says of every site and child graph that it runs, for a player that counts runs.
//
// The same script with another key (another level) is a module beside the first.

#include <cstdlib>
#include <filesystem>
#include <format>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "../../src/classes/access.hpp"
#include "bmmo_headless_plugin_registry.h"
#include "make.hpp"
#include "null_managers.hpp"
#include "reck2/blocks/runner.hpp"

void reck2_all_kernels(std::vector<reck2::blocks::Kernel>& out);

namespace {

namespace fs = std::filesystem;
using reck2::own::Access;

[[noreturn]] void end(int result) {
    std::cout.flush();
    std::_Exit(result);  // the engine's plugins are not made for an end in the middle
}

[[noreturn]] void fail(const std::string& what) {
    std::cerr << "reck2_aot: " << what << std::endl;
    end(1);
}

void check(CKERROR result, const std::string& what) {
    if (result != CK_OK)
        fail(what + ": error " + std::to_string(result));
}

CKContext& start(const fs::path& root) {
    check(CKStartUp(), "CKStartUp");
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

    CKContext* context = nullptr;
    check(CKCreateContext(&context, nullptr, 0, 0), "CKCreateContext");
    context->SetVirtoolsVersion(CK_VIRTOOLS_DEV, 0x2000043);
    const auto path = [&](int category, const fs::path& folder) {
        XString s(folder.string().c_str());
        context->GetPathManager()->AddPath(category, s);
    };
    path(DATA_PATH_IDX, root);
    path(DATA_PATH_IDX, root / "3D Entities");
    path(BITMAP_PATH_IDX, root / "Textures");
    path(SOUND_PATH_IDX, root / "Sounds");
    CKRECT rect{0, 0, 640, 480};
    CKRenderManager* const render = context->GetRenderManager();
    if (render->GetRenderDriverCount() > 0)
        render->CreateRenderContext(nullptr, 0, &rect, FALSE, 32);
    return *context;
}

// The first file is the composition, every other one goes into its level as the block Object Load does it.
void load(CKContext& context, const std::string& file, bool composition) {
    CKObjectArray* const objects = CreateCKObjectArray();
    if (composition) {
        CKFile* const reader = context.CreateCKFile();
        check(reader->OpenFile(const_cast<CKSTRING>(file.c_str()), CK_LOAD_DEFAULT), "open " + file);
        check(reader->LoadFileData(objects), "load " + file);
        context.DeleteCKFile(reader);
    } else {
        context.SetAutomaticLoadMode(CKLOAD_OK, CKLOAD_OK, CKLOAD_USECURRENT, CKLOAD_USECURRENT);
        check(context.Load(const_cast<CKSTRING>(file.c_str()), objects,
                           static_cast<CK_LOAD_FLAGS>(CK_LOAD_DEFAULT | CK_LOAD_AUTOMATICMODE | CK_LOAD_AS_DYNAMIC_OBJECT)),
              "load " + file);
        CKLevel* const level = context.GetCurrentLevel();
        level->BeginAddSequence(TRUE);
        for (objects->Reset(); !objects->EndOfList(); objects->Next())
            if (CKObject* const o = objects->GetData(&context))
                level->AddObject(o);
        level->BeginAddSequence(FALSE);
    }
    DeleteCKObjectArray(objects);
    if (!context.GetCurrentLevel())
        fail("no level in " + file);
}

CKBehavior& script_called(CKContext& context, const std::string& name) {
    const int n = context.GetObjectsCountByClassID(CKCID_BEHAVIOR);
    const CK_ID* const ids = context.GetObjectsListByClassID(CKCID_BEHAVIOR);
    for (int i = 0; i < n; ++i) {
        auto* const b = static_cast<CKBehavior*>(context.GetObject(ids[i]));
        if (b && b->GetType() == CKBEHAVIORTYPE_SCRIPT && b->GetName() && name == b->GetName())
            return *b;
    }
    fail("no script is called " + name);
}

}  // namespace

int main(int argc, char** argv) {
    const bool counted = argc > 1 && std::string_view(argv[1]) == "--counted";
    if (counted) {
        --argc;
        ++argv;
    }
    if (argc < 7)
        fail("usage: reck2_aot [--counted] ROOT OUT HOST COMPILER SCRIPT FILE...");
    const fs::path root = fs::canonical(argv[1]);
    const std::string host = argv[3], compiler = argv[4], name = argv[5];

    CKContext& context = start(root);
    std::vector<reck2::blocks::Kernel> kernels;
    reck2_all_kernels(kernels);
    const std::unique_ptr<reck2::blocks::GraphRunner> runner = reck2::blocks::make_runner(context, kernels, true);
    for (int i = 6; i < argc; ++i)
        load(context, (root / argv[i]).string(), i == 6);

    CKBehavior& script = script_called(context, name);
    const reck2::own::Engine& engine = Access::engine(&context);
    runner->prepare();
    const auto* const instance = runner->driver().instance(*engine.scripts.nodes.find(Access::id(&script)));
    if (!instance)
        fail(name + " has no code");
    const reck2::blocks::Sites sites = reck2::blocks::sites_of(*instance, engine);
    try {
        const reck2::lean::ModuleFiles files =
            reck2::aot::make_module(argv[2], reck2::aot::need_of(*instance, sites, host, name, counted), *instance, sites, compiler);
        std::cout << std::format("{}: {} behaviours, {} of them sites, {} bytes\n", files.binary.string(),
                                 instance->compiled->source.behaviors.size(), sites.placement.sites.size(), fs::file_size(files.binary));
    } catch (const std::runtime_error& e) {
        fail(e.what());
    }
    end(0);
}
