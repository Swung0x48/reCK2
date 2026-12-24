// The printed script of lean_test, compiled as a build of printed code does it.
#include "reck2/lean/native_steps.hpp"

namespace {
#include "data/printed_graph.cpp"
}

const reck2::lean::native::Module& printed_graph() {
    return script_graph::module;
}
