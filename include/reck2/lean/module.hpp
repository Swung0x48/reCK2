#pragma once

// A printed script as a binary of its own (docs/spec/native-code.md section 4): where it lies, what it has to agree with,
// and loading it. The folder of modules has two levels, the engine and then the host with its tier:
//
//   <root>/<engine>/<host>/<script>-<8 digits>.dll|.so, .cpp, .manifest
//
// The manifest is the text of everything the module was made for. An engine writes the same text of itself and of its
// script and loads the module only if the two are equal in every byte, before any code of the module has run. The digits
// are a hash of the manifest, so that two structures of one name lie side by side; to the loader they say nothing.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "reck2/lean/native.hpp"

namespace reck2::lean {

struct ModuleNeed {
    std::string engine;   // what its block sources, headers and table are (blocks::engine_name); a folder's name
    std::string options;  // what they are compiled with, floating point above all (blocks::module_options); one line
    std::string host;     // whose layout, and which tier; a folder's name
    std::string script;   // module_name of the script's name
    std::vector<std::uint32_t> key;  // key_of
};

// The script's name as its files and its printed code have it: every byte but ASCII letters and digits is a '_'.
std::string module_name(std::string script);

std::string manifest(const ModuleNeed& need);

struct ModuleFiles {
    std::filesystem::path source, binary, manifest;
};
// Where the one who makes a module puts it.
ModuleFiles module_files(const std::filesystem::path& root, const ModuleNeed& need);

struct LoadedModule {
    std::shared_ptr<const native::Module> module;  // null: none; holds the binary
    std::string refused;                           // else a line for each module of that name: its path in UTF-8, why it was not taken
};
// The module among those of the script's name in its folder whose manifest is the wanted one. To be asked once for a
// structure, when it is loaded, and what it refuses said then. What else lies in the folder under such a name is refused
// too, and never a reason to throw. `engine`: what the module's entry is given (blocks::EngineTable).
LoadedModule load_module(const std::filesystem::path& root, const ModuleNeed& need, const void* engine);

}  // namespace reck2::lean
