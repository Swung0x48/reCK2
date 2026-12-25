#pragma once

// The second step to a module (docs/spec/native-code.md section 4): the compiler. What it compiles was printed before, by
// an engine with the script at hand (blocks::print_module); it is run where no engine is.

#include <filesystem>
#include <string>

namespace reck2::aot {

// Compiles every script that is printed and pending for this build's engine in the folder of modules `out`, `jobs` of them
// at a time, with `compiler`, the arguments of this build's kit (reck2_module_kit) and what else the manifest's options
// have. Scripts of one text and the same options are compiled once, and each gets a copy of the binary. Then loads each once,
// as an engine does, and only then gives it its manifest. Says on stdout how each went, a line for each; the
// compiler's own words go where this program's do. How many failed: they stay pending.
int compile_modules(const std::filesystem::path& out, const std::string& compiler, unsigned jobs);

}  // namespace reck2::aot
