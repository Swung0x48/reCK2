#pragma once

// The folders of modules of an engine (docs/spec/native-code.md section 4): asked for the printed code of a script, and
// given the text of one that has none. A part of reck2_engine_table (reck2_module_kit): whoever only runs scripts need
// not have it. No compiler is ever called here; that is tools/aot.

#include <filesystem>
#include <string>
#include <vector>

#include "VxWindowFunctions.h"

#include "reck2/blocks/runner.hpp"
#include "reck2/blocks/sites.hpp"
#include "reck2/lean/module.hpp"

namespace reck2::blocks {

// Where an engine looks without being told: beside its program. In the header, since only a whole engine has VxMath's
// function; on some systems that names the program's folder with a separator behind, whose parent is the same.
inline std::filesystem::path default_modules() {
    return std::filesystem::path(VxGetModuleFileName(nullptr).CStr()).parent_path() / "reck2-modules";
}

// What a module of `script` has to be for this engine. `name`: the script's; `counted`: it says of every site and child
// graph that it runs (native::Host::visited), and is another module for that.
lean::ModuleNeed need_of(const GraphRunner::Instance& script, const Sites& sites, const std::string& host, const std::string& name,
                         bool counted = false);

// For GraphRunner::use_printed: the modules of `host` in the folders, the first of them first. They are read and loaded
// now, never again. For each script name and key without a module stderr is told so once, with what is wrong with those
// that look like it. Null if there is no module at all, which is said now and once.
GraphRunner::FindPrinted shelf(const std::vector<std::filesystem::path>& roots, const std::string& host);

// Writes the script's printed source and its manifest, as pending, into the folder of modules `root`, unless it is there
// or made already. What went wrong, else empty.
std::string print_module(const std::filesystem::path& root, const lean::ModuleNeed& need, const GraphRunner::Instance& script,
                         const Sites& sites);

// As `find`, which may be null, and prints every script it is asked for into `root`, those of one key once. What cannot be
// printed is said on stderr.
GraphRunner::FindPrinted printing(std::filesystem::path root, std::string host, GraphRunner::FindPrinted find);

}  // namespace reck2::blocks
