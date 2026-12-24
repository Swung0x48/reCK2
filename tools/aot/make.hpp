#pragma once

// One script as a module (docs/spec/native-code.md section 4): what reck2_aot does with a script of the game, and
// tests/site_test.cpp with a small one of its own.

#include <filesystem>
#include <string>

#include "reck2/blocks/sites.hpp"
#include "reck2/lean/module.hpp"

namespace reck2::aot {

using Instance = lean::Instance<own::OwnHost>;

// What a module of `script` has to be for the engine that is running. `name`: any; the module's is made of it.
lean::ModuleNeed need_of(const Instance& script, const blocks::Sites& sites, const std::string& host, std::string name);

// Prints the script, compiles it with `compiler` and the arguments of this build's kit (reck2_module_kit), writes source,
// binary and manifest into the folder of modules `out` and loads the module once, as an engine does. The compiler's own
// words go where this program's do. Throws std::runtime_error with what went wrong.
lean::ModuleFiles make_module(const std::filesystem::path& out, const lean::ModuleNeed& need, const Instance& script,
                              const blocks::Sites& sites, const std::string& compiler);

}  // namespace reck2::aot
