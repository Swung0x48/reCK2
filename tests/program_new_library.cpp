// A library as printed scripts are one, less the scripts, whose two functions make and free blocks (program_new_test).

#include <vector>

#include "reck2/blocks/library.hpp"

namespace {
using Block = std::vector<int>;  // two allocations
}

RECK2_SCRIPT_LIBRARY(program_new);
const reck2::lean::native::Library reck2_script_library_program_new{
    reck2::lean::native::LibraryFormat, "", "", "", "none", "none", {}, &reck2::blocks::take_engine};

RECK2_EXPORT void* reck2_test_make() { return new Block(100); }
RECK2_EXPORT void reck2_test_free(void* block) { delete static_cast<Block*>(block); }
