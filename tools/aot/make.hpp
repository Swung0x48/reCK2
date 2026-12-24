#pragma once

// One script as a module (docs/spec/native-code.md section 4): what reck2_aot does with a script of the game, and
// tests/site_test.cpp with a small one of its own.

#include <filesystem>
#include <string>

#include "reck2/blocks/shelf.hpp"
#include "reck2/blocks/sites.hpp"
#include "reck2/lean/module.hpp"

namespace reck2::aot {

using Instance = blocks::GraphRunner::Instance;
using blocks::need_of;

// Prints the script, compiles it with `compiler`, the arguments of this build's kit (reck2_module_kit) and what else
// need.options has, which the printed text does not depend on, writes source,
// binary and manifest into the folder of modules `out` and loads the module once, as an engine does. The compiler's own
// words go where this program's do. Throws std::runtime_error with what went wrong.
lean::ModuleFiles make_module(const std::filesystem::path& out, const lean::ModuleNeed& need, const Instance& script,
                              const blocks::Sites& sites, const std::string& compiler);

}  // namespace reck2::aot
