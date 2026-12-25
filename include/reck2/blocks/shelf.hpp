#pragma once

// The folder of modules of an engine (docs/spec/native-code.md section 4), asked for the printed code of a script. A part
// of reck2_engine_table (reck2_module_kit): whoever only runs scripts need not have it.

#include <filesystem>
#include <string>

#include "reck2/blocks/runner.hpp"
#include "reck2/blocks/sites.hpp"
#include "reck2/lean/module.hpp"

namespace reck2::blocks {

// What a module of `script` has to be for this engine. `name`: the script's; `counted`: it says of every site and child
// graph that it runs (native::Host::visited), and is another module for that.
lean::ModuleNeed need_of(const GraphRunner::Instance& script, const Sites& sites, const std::string& host, const std::string& name,
                         bool counted = false);

// For GraphRunner::use_printed: looks into `root` for the modules of `host`. What is refused is said on stderr, once
// for each script name and key.
GraphRunner::FindPrinted shelf(std::filesystem::path root, std::string host);

}  // namespace reck2::blocks
