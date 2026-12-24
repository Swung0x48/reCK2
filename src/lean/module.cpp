#include "reck2/lean/module.hpp"

#include <algorithm>
#include <format>
#include <fstream>
#include <functional>
#include <sstream>
#include <string_view>
#include <system_error>

#include "reck2/codec/binary.hpp"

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

// Not string(), which throws for a character that the system's code page does not have.
std::string utf8(const fs::path& path) {
    try {
        const std::u8string text = path.u8string();
        return {text.begin(), text.end()};
    } catch (const std::system_error&) {
        return "a file whose name is no Unicode";
    }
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

// The binary beside a manifest that is the wanted one.
LoadedModule take(const fs::path& file, const ModuleNeed& need, const void* engine) {
    std::shared_ptr<void> binary = open(file);
    if (!binary)
        return {nullptr, "the system does not load it"};
    native::Entry* const enter = entry(binary.get());
    if (!enter)
        return {nullptr, "it has no entry"};
    const native::Module* const module = enter(engine);
    if (!std::ranges::equal(module->key, need.key))
        return {nullptr, "the binary is of another key than its manifest"};
    module->prepare();
    return {{std::move(binary), module}, {}};
}

}  // namespace

std::string module_name(std::string script) {
    const auto stays = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); };
    std::ranges::replace_if(script, std::not_fn(stays), '_');
    return script;
}

std::string manifest(const ModuleNeed& need) {
    std::string text = std::format("{}\nengine {}\noptions {}\nhost {}\nscript {}\nkey", Format, need.engine, need.options, need.host, need.script);
    for (const std::uint32_t word : need.key)
        text += std::format(" {}", word);
    return text + "\n";
}

ModuleFiles module_files(const fs::path& root, const ModuleNeed& need) {
    const std::string text = manifest(need);
    std::vector<std::uint32_t> bytes;
    for (const char c : text)
        bytes.push_back(static_cast<unsigned char>(c));
    const std::uint64_t hash = codec::hash(bytes);
    const std::string name = std::format("{}-{:08x}", need.script, static_cast<std::uint32_t>(hash));
    const fs::path folder = root / need.engine / need.host;
    return {folder / (name + ".cpp"), folder / (name + Extension), folder / (name + ".manifest")};
}

LoadedModule load_module(const fs::path& root, const ModuleNeed& need, const void* engine) {
    const std::string wanted = manifest(need);
    const fs::path name = need.script + "-";
    std::string refused;
    // Nothing here throws for what lies in the folder: a manifest that cannot be read is an empty text, which is refused.
    std::error_code error;
    const fs::path folder = fs::absolute(root, error) / need.engine / need.host;
    for (fs::directory_iterator file(folder, error); file != fs::directory_iterator(); file.increment(error)) {
        const fs::path& path = file->path();
        if (path.extension() != ".manifest" || !path.filename().native().starts_with(name.native()))
            continue;
        std::ostringstream text;
        text << std::ifstream(path, std::ios::binary).rdbuf();
        const std::string found = text.str();
        const fs::path binary = fs::path(path).replace_extension(Extension);
        LoadedModule loaded = found == wanted ? take(binary, need, engine) : LoadedModule{nullptr, difference(found, wanted)};
        if (loaded.module)
            return loaded;
        refused += std::format("{} is not used: {}\n", utf8(binary), loaded.refused);
    }
    return {nullptr, refused};
}

}  // namespace reck2::lean
