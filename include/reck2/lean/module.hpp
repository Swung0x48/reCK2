#pragma once

// A printed script as a binary of its own (docs/spec/native-code.md section 4): where it lies, what it has to agree with,
// and loading it. The folder of modules has two levels, the engine and then the host with its tier:
//
//   <root>/<engine>/<host>/<script>-<8 digits>.cpp, .pending or .manifest, .dll|.so
//
// The manifest is the text of everything the module was made for. Whoever prints a script writes it as .pending beside the
// source; whoever compiles that gives it its last name when the binary is there and loads (tools/aot). An engine looks at
// the folder once, when it starts (Modules): no code of a module runs whose engine, options or host are not the engine's
// own to the byte, and a script gets one only if the rest is, too, but for its name: scripts with other names and the same
// code share a module. The digits are a hash of the manifest, so that two structures of one name lie side by side; to the
// loader they say nothing.

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "reck2/lean/native.hpp"

namespace reck2::lean {

struct ModuleNeed {
    std::string engine;   // what its block sources, headers and table are (blocks::engine_name); a folder's name
    std::string options;  // what they are compiled with, floating point above all (blocks::module_options); one line
    std::string host;     // whose layout, and which tier; a folder's name
    std::string script;   // module_name of the script's name
    std::vector<std::uint32_t> key;  // key_of

    bool operator==(const ModuleNeed&) const = default;
};

// The script's name as its files and its printed code have it: every byte but ASCII letters and digits is a '_'.
std::string module_name(std::string script);

std::string manifest(const ModuleNeed& need);
// What the text is the manifest of; none if it is not one to the byte.
std::optional<ModuleNeed> read_manifest(const std::string& text);
// The bytes of a file; empty if it cannot be read.
std::string read_text(const std::filesystem::path& file);

struct ModuleFiles {
    std::filesystem::path source, pending, binary, manifest;
};
// Where the one who makes a module puts it.
ModuleFiles module_files(const std::filesystem::path& root, const ModuleNeed& need);

struct LoadedModule {
    std::shared_ptr<const native::Module> module;  // null: none; holds the binary
    std::string refused;                           // else why
};
// The binary made for `need`. `engine`: what the module's entry is given (blocks::EngineTable).
LoadedModule load_module(const std::filesystem::path& binary, const ModuleNeed& need, const void* engine);

// The modules an engine has for its scripts, each loaded once and held.
class Modules {
public:
    // `options`: what its modules are compiled with; what stands behind them in a manifest makes another module.
    Modules(std::string engine, std::string options, std::string host)
        : engine_(std::move(engine)), options_(std::move(options)), host_(std::move(host)) {}

    // Reads the folder of the engine and host below `root` and loads what is in it. Of two that are alike the first added
    // stays. What else lies there under such a name is refused, and never a reason to throw. `engine`: see load_module.
    void add(const std::filesystem::path& root, const void* engine);
    bool empty() const { return found_.empty(); }

    // The one whose manifest is the wanted one but for the script's name, or null; reads no file.
    std::shared_ptr<const native::Module> find(const ModuleNeed& need) const;
    // If there is none: a line for each module of the script's name or key, its path in UTF-8 and why it is not taken. Empty:
    // there is no such module. Goes over every manifest, so it is asked once for what is said once.
    std::string why_not(const ModuleNeed& need) const;

private:
    struct Found {
        std::filesystem::path binary;
        std::string text;     // the manifest
        std::string refused;  // why the binary is not loaded, if the manifest is not the reason
    };

    std::string engine_, options_, host_;
    std::vector<Found> found_;
    std::map<std::pair<std::vector<std::uint32_t>, std::string>, std::shared_ptr<const native::Module>> loaded_;  // by key and options
};

}  // namespace reck2::lean
