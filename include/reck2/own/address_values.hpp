#pragma once

// The values of the scripts that are addresses, which script_state.hpp leaves out: what they point to, in bytes that leave
// the process, and made again where the objects are there and every other value has its place (ScriptSection calls it).
//
// By what the value is:
//
//   zero                   its size
//   a dependency option    its flags and entries
//   a collection           its CK_IDs, which are the ones of the object table
//   another type's own     what the type's save function writes (a 2D curve)
//   a buffer of a block    by the block's prototype: one that its callback for CKM_BEHAVIORLOAD fills is told to load, a
//                          Calculator is also run once for its expression; a buffer that is a struct of plain values is
//                          written by its members
//
// write() refuses a value it does not know and names it.
//
// The bytes: words, little-endian: Format | a count, then of each value: CK_ID | Way | a length and its bytes | the same
// count and CK_ID for the blocks that are told to load, with the expression of a Calculator.

#include <cstdint>
#include <span>
#include <string>
#include <vector>

class CKContext;

namespace reck2::own {

class AddressValues {
public:
    explicit AddressValues(CKContext& context) : ck_(context) {}

    std::vector<std::uint8_t> write();
    bool read(std::span<const std::uint8_t> bytes);
    const std::string& refused() const { return refused_; }

private:
    bool refuse(std::string why);

    CKContext& ck_;
    std::string refused_;
};

}  // namespace reck2::own
