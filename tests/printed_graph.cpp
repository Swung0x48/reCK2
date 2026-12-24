// The printed script of lean_test, compiled as a build of printed code does it.
#include "reck2/lean/native_steps.hpp"

#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wunused-variable"  // a table of priorities nobody asks for
#endif

namespace {
#include "data/printed_graph.cpp"
}

const reck2::lean::native::Module& printed_graph() {
    return script_graph::module;
}
