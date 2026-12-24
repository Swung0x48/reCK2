#pragma once

// A printed script as a binary of its own (docs/spec/native-code.md section 4): where it lies, what it has to agree with,
// and loading it. The folder of modules has two levels, the engine and then the host with its tier:
//
//   <root>/<engine>/<host>/<script>.dll|.so, .cpp, .manifest
//
// The manifest is the text of everything the module was made for. An engine writes the same text of itself and of its
// script and loads the module only if the two are equal in every byte, before any code of the module has run.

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
    std::string script;   // an identifier (print_cpp)
    std::vector<std::uint32_t> key;  // key_of
};

std::string manifest(const ModuleNeed& need);

struct ModuleFiles {
    std::filesystem::path source, binary, manifest;
};
ModuleFiles module_files(const std::filesystem::path& root, const ModuleNeed& need);

struct LoadedModule {
    std::shared_ptr<const native::Module> module;  // null: none; holds the binary
    std::string refused;                           // why, if there is one that was not taken
};
// `engine`: what the module's entry is given (blocks::EngineTable).
LoadedModule load_module(const std::filesystem::path& root, const ModuleNeed& need, const void* engine);

}  // namespace reck2::lean
