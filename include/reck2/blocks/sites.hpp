#pragma once

// What a script made of reCK2's classes is printed with (lean/print_cpp.hpp): its own layout, and of every block that
// can have a site the shape, read from its wiring as links are (link.hpp).

#include <memory>
#include <vector>

#include "reck2/blocks/buffer_local.hpp"
#include "reck2/lean/in_layout.hpp"
#include "reck2/own/engine.hpp"
#include "reck2/own/own_host.hpp"

namespace reck2::lean {
struct IndexedProgram;
}

namespace reck2::blocks {

struct Sites {
    lean::InLayout placement;
    std::vector<const void*> refs;  // Frame::ref: the addresses the shapes name

    // What the shapes and the addresses were read from (Link::entries): they hold while none of it changes or ends.
    std::vector<program::Ref> entries;
    // The parameters whose bytes `refs` names. One that moves and keeps its size only gets another address there.
    struct Value {
        program::ParamId parameter;
        std::uint32_t ref = 0;
    };
    std::vector<Value> values;
    struct Buffer {
        Value source;
        BufferPlace local;
    };
    std::vector<Buffer> buffers;
    bool regions = false;  // indexed code binds a separate slice of refs per site
    const lean::IndexedProgram* stitched = nullptr;
    std::shared_ptr<const void> code;  // what was stitched for it is there as long as somebody has this
};

// `script`: with its records in its block (OwnHost::pack). The shapes and addresses hold until the script or a type
// changes, or a value gets another place (own::Follower); blocks::Printed watches for that.
Sites sites_of(const lean::Instance<own::OwnHost>& script, const own::Engine& engine);

}  // namespace reck2::blocks
