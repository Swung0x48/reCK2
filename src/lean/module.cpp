#include "reck2/lean/module.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <fstream>
#include <functional>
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

// From the line of the key on.
std::string_view key_line(std::string_view text) {
    return text.substr(std::min(text.rfind("\nkey"), text.size()));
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

// What manifest() writes, taken apart. Nothing else gets through, and it is not written again to see that: an engine reads
// a hundred of them when it starts.
std::optional<ModuleNeed> read_manifest(const std::string& text) {
    std::string_view left = text;
    const auto take = [&left](std::string_view next) {
        const bool there = left.starts_with(next);
        left.remove_prefix(there ? next.size() : 0);
        return there;
    };
    ModuleNeed need;
    if (!take(Format))
        return std::nullopt;
    using Line = std::pair<std::string_view, std::string*>;
    for (const auto& [name, value] : {Line("\nengine ", &need.engine), Line("\noptions ", &need.options), Line("\nhost ", &need.host), Line("\nscript ", &need.script)}) {
        if (!take(name))
            return std::nullopt;
        *value = left.substr(0, left.find('\n'));
        left.remove_prefix(value->size());
    }
    if (!take("\nkey"))
        return std::nullopt;
    while (take(" ")) {
        const auto [end, error] = std::from_chars(left.data(), left.data() + left.size(), need.key.emplace_back());
        const std::string_view digits = left.substr(0, static_cast<std::size_t>(end - left.data()));
        if (error != std::errc() || (digits.size() > 1 && digits.front() == '0'))
            return std::nullopt;
        left.remove_prefix(digits.size());
    }
    return left == "\n" ? std::optional(std::move(need)) : std::nullopt;
}

std::string read_text(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::string text;
    for (char part[4096]; in.read(part, sizeof(part)), in.gcount() > 0;)
        text.append(part, static_cast<std::size_t>(in.gcount()));
    return text;
}

ModuleFiles module_files(const fs::path& root, const ModuleNeed& need) {
    const std::string text = manifest(need);
    std::vector<std::uint32_t> bytes;
    for (const char c : text)
        bytes.push_back(static_cast<unsigned char>(c));
    const std::uint64_t hash = codec::hash(bytes);
    const std::string name = std::format("{}-{:08x}", need.script, static_cast<std::uint32_t>(hash));
    const fs::path folder = root / need.engine / need.host;
    return {folder / (name + ".cpp"), folder / (name + ".pending"), folder / (name + Extension), folder / (name + ".manifest")};
}

LoadedModule load_module(const fs::path& file, const ModuleNeed& need, const void* engine) {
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

void Modules::add(const fs::path& root, const void* engine) {
    std::error_code error;
    const fs::path folder = fs::absolute(root, error) / engine_ / host_;
    for (fs::directory_iterator file(folder, error); file != fs::directory_iterator(); file.increment(error)) {
        if (file->path().extension() != ".manifest")
            continue;
        found_.push_back({fs::path(file->path()).replace_extension(Extension), read_text(file->path()), {}});
        Found& found = found_.back();
        const std::optional<ModuleNeed> need = read_manifest(found.text);
        if (!need || need->engine != engine_ || need->host != host_ || !need->options.starts_with(options_))
            continue;
        const std::pair key(need->key, need->options);
        if (loaded_.contains(key))
            continue;
        LoadedModule loaded = load_module(found.binary, *need, engine);
        if (loaded.module)
            loaded_.emplace(key, std::move(loaded.module));
        found.refused = std::move(loaded.refused);
    }
}

std::shared_ptr<const native::Module> Modules::find(const ModuleNeed& need) const {
    const auto it = loaded_.find({need.key, need.options});
    return it != loaded_.end() ? it->second : nullptr;
}

std::string Modules::why_not(const ModuleNeed& need) const {
    const std::string wanted = manifest(need);
    const fs::path name = need.script + "-";
    std::string refused;
    for (const Found& f : found_)
        if (f.binary.filename().native().starts_with(name.native()) || key_line(f.text) == key_line(wanted))
            refused += std::format("{} is not used: {}\n", utf8(f.binary), f.refused.empty() ? difference(f.text, wanted) : f.refused);
    return refused;
}

}  // namespace reck2::lean
