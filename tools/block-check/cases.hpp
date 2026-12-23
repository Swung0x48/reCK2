#pragma once

#include <string>
#include <vector>

#include "world.hpp"

namespace block_check {

// What the generated wiring must do differently for a block.
struct Case {
    CKGUID guid;
    void (*prepare)(World&, Random&) = nullptr;  // in place of random settings
    bool tame = false;                           // no special values: the block itself breaks on them
    bool one_input = false;                      // one active input port at a time, for the same reason
    bool defaults = false;                       // the prototype's own values and an even frame time: others never end or crash the block
    bool picture = false;                        // World's: it looks at the mouse or draws
};

const Case* case_of(CKGUID guid);

// TT Extra's.
void make_extra(World& world, Random& random);

// calls.cpp
int check_calls(const std::vector<reck2::blocks::Kernel>& kernels, int render_engine);

// links.cpp
int check_links(const std::vector<reck2::blocks::Kernel>& kernels, int render_engine);

// cost.cpp
int cost(const std::vector<reck2::blocks::Kernel>& kernels, const std::string& which, int render_engine);

// floor.cpp
int floor_of_graphs(int render_engine, int rounds);

}  // namespace block_check
