// The two steps to a module of a script (docs/spec/native-code.md section 4), each a run of its own.
//
//   reck2_aot [--counted] ROOT OUT HOST SCRIPT FILE...
//
// prints one script of the game. The player does it for all it plays (--print-modules), and only that has the scripts as
// it changes them. ROOT: the game's folder. OUT: the folder of modules (lean/module.hpp), HOST: its second level, for whom
// the module is. SCRIPT: the script's name. FILE...: the composition (base.cmo), then what the game loads into its level
// before the script is there, named from ROOT. --counted: the module says of every site and child graph that it runs, for a
// player that counts runs; the text is the same.
//
//   reck2_aot --compile OUT [--jobs N] [--compiler COMPILER]
//
// compiles what is printed there and has no module yet, whoever printed it, N at a time (1). COMPILER: as the system finds
// it, else the one this program was built with; its arguments come from this build's kit (reck2_module_kit), so it is one
// that takes those: MSVC's on Windows, which wants its environment set, GCC or Clang elsewhere.

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "../../src/classes/access.hpp"
#include "bmmo_headless_plugin_registry.h"
#include "make.hpp"
#include "null_managers.hpp"
#include "reck2/blocks/runner.hpp"
#include "reck2/blocks/shelf.hpp"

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

void print(bool counted, int argc, char** argv) {
    const fs::path root = fs::canonical(argv[0]);
    const std::string host = argv[2], name = argv[3];

    CKContext& context = start(root);
    std::vector<reck2::blocks::Kernel> kernels;
    reck2_all_kernels(kernels);
    const std::unique_ptr<reck2::blocks::GraphRunner> runner = reck2::blocks::make_runner(context, kernels, true);
    constexpr int First = 4;
    for (int i = First; i < argc; ++i)
        load(context, (root / argv[i]).string(), i == First);

    CKBehavior& script = script_called(context, name);
    const reck2::own::Engine& engine = Access::engine(&context);
    runner->prepare();
    const auto* const instance = runner->driver().instance(*engine.scripts.nodes.find(Access::id(&script)));
    if (!instance)
        fail(name + " has no code");
    const reck2::blocks::Sites sites = reck2::blocks::sites_of(*instance, engine);
    const reck2::lean::ModuleNeed need = reck2::blocks::need_of(*instance, sites, host, name, counted);
    if (const std::string wrong = print_module(argv[1], need, *instance, sites); !wrong.empty())
        fail(name + " is not printed: " + wrong);
    std::cout << module_files(argv[1], need).source.string() << ": " << instance->compiled->source.behaviors.size() << " behaviours, "
              << sites.placement.sites.size() << " of them sites\n";
    end(0);
}

int compile(int argc, char** argv) {
    std::string compiler = RECK2_MODULE_COMPILER;
    unsigned jobs = 1;
    for (int i = 1; i + 1 < argc; i += 2)
        if (const std::string_view option = argv[i]; option == "--jobs")
            jobs = static_cast<unsigned>(std::strtoul(argv[i + 1], nullptr, 10));
        else if (option == "--compiler")
            compiler = argv[i + 1];
        else
            fail("not an option: " + std::string(option));
    return reck2::aot::compile_modules(argv[0], compiler, jobs) == 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    const std::string_view way = argc > 1 ? argv[1] : "";
    if (way == "--compile" && argc % 2 == 1)
        return compile(argc - 2, argv + 2);
    const int options = way == "--counted" ? 2 : 1;
    if (argc - options < 5)
        fail("usage: reck2_aot [--counted] ROOT OUT HOST SCRIPT FILE... | reck2_aot --compile OUT [--jobs N] [--compiler COMPILER]");
    print(options == 2, argc - options, argv + options);
}
