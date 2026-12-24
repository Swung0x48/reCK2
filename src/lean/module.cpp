#include "reck2/lean/module.hpp"

#include <algorithm>
#include <format>
#include <fstream>
#include <iterator>
#include <string_view>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace reck2::lean {

namespace {

namespace fs = std::filesystem;

constexpr std::string_view Format = "reck2-module 1";
#if defined(_WIN32)
constexpr const char* Extension = ".dll";
#else
constexpr const char* Extension = ".so";
#endif

// Null if the system does not load it.
std::shared_ptr<void> open(const fs::path& file) {
#if defined(_WIN32)
    if (const HMODULE binary = LoadLibraryW(file.c_str()))
        return {binary, [](void* b) { FreeLibrary(static_cast<HMODULE>(b)); }};
#else
    if (void* const binary = dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL))
        return {binary, [](void* b) { dlclose(b); }};
#endif
    return {};
}

native::Entry* entry(void* binary) {
#if defined(_WIN32)
    return reinterpret_cast<native::Entry*>(GetProcAddress(static_cast<HMODULE>(binary), native::EntryName));
#else
    return reinterpret_cast<native::Entry*>(dlsym(binary, native::EntryName));
#endif
}

// The line of `wanted` in which `found` is another text, with what each has from there on.
std::string difference(std::string_view found, std::string_view wanted) {
    const std::size_t at = static_cast<std::size_t>(std::ranges::mismatch(found, wanted).in1 - found.begin());
    const std::size_t in_line = std::min(at, wanted.size() - 1);  // `found` may only be longer
    const std::size_t line = wanted.rfind('\n', in_line == 0 ? 0 : in_line - 1) + 1;  // npos + 1: the first
    const auto part = [at](std::string_view s) {
        constexpr std::size_t Shown = 40;
        s = s.substr(std::min(at, s.size()), Shown);
        return s.substr(0, s.find('\n'));
    };
    const std::string_view name = wanted.substr(line, wanted.find_first_of(" \n", line) - line);
    return std::format("its \"{}\" differs at byte {} of the manifest: \"{}\", here \"{}\"", name, at, part(found), part(wanted));
}

}  // namespace

std::string manifest(const ModuleNeed& need) {
    std::string text = std::format("{}\nengine {}\noptions {}\nhost {}\nscript {}\nkey", Format, need.engine, need.options, need.host, need.script);
    for (const std::uint32_t word : need.key)
        text += std::format(" {}", word);
    return text + "\n";
}

ModuleFiles module_files(const fs::path& root, const ModuleNeed& need) {
    const fs::path folder = root / need.engine / need.host;
    return {folder / (need.script + ".cpp"), folder / (need.script + Extension), folder / (need.script + ".manifest")};
}

LoadedModule load_module(const fs::path& root, const ModuleNeed& need, const void* engine) {
    const ModuleFiles files = module_files(fs::absolute(root), need);
    std::ifstream in(files.manifest, std::ios::binary);
    if (!in)
        return {};
    const auto refused = [&](const std::string& why) { return LoadedModule{nullptr, files.binary.string() + " is not used: " + why}; };
    const std::string found{std::istreambuf_iterator<char>(in), {}};
    if (const std::string wanted = manifest(need); found != wanted)
        return refused(difference(found, wanted));
    std::shared_ptr<void> binary = open(files.binary);
    if (!binary)
        return refused("the system does not load it");
    native::Entry* const enter = entry(binary.get());
    if (!enter)
        return refused("it has no entry");
    const native::Module* const module = enter(engine);
    if (!std::ranges::equal(module->key, need.key))
        return refused("the binary is of another key than its manifest");
    module->prepare();
    return {{std::move(binary), module}, {}};
}

}  // namespace reck2::lean
