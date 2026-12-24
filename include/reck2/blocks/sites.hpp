#pragma once

// What a script made of reCK2's classes is printed with (lean/print_cpp.hpp): its own layout, and of every block that
// can have a site the shape, read from its wiring as links are (link.hpp).

#include <vector>

#include "reck2/lean/in_layout.hpp"
#include "reck2/own/engine.hpp"
#include "reck2/own/own_host.hpp"

namespace reck2::blocks {

struct Sites {
    lean::InLayout placement;
    std::vector<void*> refs;  // Frame::ref: the addresses the shapes name
};

// `script`: with its records in its block (OwnHost::pack). The shapes and addresses hold until the script or a type
// changes, or a value gets another place (own::Follower).
Sites sites_of(const lean::Instance<own::OwnHost>& script, const own::Engine& engine);

}  // namespace reck2::blocks
