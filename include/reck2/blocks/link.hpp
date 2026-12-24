#pragma once

// The address table of one linked block (docs/spec/block-table.md section 3):
// where the values of its parameters and the bits of its ports are, resolved
// once from the block as it is wired. CKBehavior::SetBlockLink (host patch
// ck2/0113) hangs it on the block; the views (view.hpp) read it.
//
// A link names memory of CK objects. Whoever makes it takes it away before
// that memory moves or the wiring changes (unlink, call.hpp): patch 0105 says
// when. One taken away while its block runs lives on until the call has
// returned. In an engine that is class Links (links.hpp).

#include <cstdint>
#include <memory>
#include <vector>

#include "CKAll.h"

#include "reck2/lean/block_table.hpp"

struct CKBlockLink {
    // What CK does after an output is written: the bytes also go here, in
    // CKParameterOut::DataChanged's order, the destinations of destinations
    // included.
    struct Copy {
        void* to = nullptr;
        std::uint32_t bytes = 0;
        bool operator==(const Copy&) const = default;
    };
    // One parameter. data is null when only CK's own interface does it right:
    // no source, a source an operation computes, a buffer that changes size, a
    // destination whose type has a copy function of its own.
    struct Operand {
        void* data = nullptr;
        std::uint32_t size = 0;
        std::uint32_t first = 0;  // outputs: copies[first, first + count)
        std::uint32_t count = 0;
        bool operator==(const Operand&) const = default;
    };

    std::uint32_t inputs = 0, outputs = 0, locals = 0, in_ports = 0, out_ports = 0;
    const Operand* input = nullptr;
    const Operand* output = nullptr;
    const Operand* local = nullptr;
    CKDWORD* const* in_port = nullptr;  // the word with the port's CK_BEHAVIORIO_ACTIVE bit
    CKDWORD* const* out_port = nullptr;
    const Copy* copies = nullptr;
    Operand target;              // the target parameter's value; null as above, or no target parameter
    CK_CLASSID target_class = 0;  // what the object must be (CKBehavior::GetTarget)
    // Set only while the instruction runs the block (view.hpp, CKBehavior::Run):
    // the outputs it opens are bits here, output 0 the lowest, not in their words.
    std::uint64_t* opened = nullptr;
};

namespace reck2::blocks {

// A link, what it points into, and what it was read from.
struct Link : CKBlockLink {
    std::vector<Operand> operands;
    std::vector<CKDWORD*> ports;
    std::vector<Copy> all_copies;
    // The block, its ports and parameters, and everything on the way to a value
    // (shared inputs, sources, destinations of destinations): the link is as it
    // is because of these, whether it reaches their memory or leaves them to CK.
    std::vector<CKObject*> objects;
};

// Values of the parameter's type keep their size.
bool fixed_size(CKParameter* p);

// Whether a block of this kind may run as something else than CK's own: one whose row says NeedsSources only when every
// input has a source.
bool has_its_sources(const lean::BlockRow& row, CKBehavior* block);

// Reads the block's wiring. The block itself is left alone.
std::unique_ptr<Link> link_block(CKBehavior* block);

}  // namespace reck2::blocks
