#include "reck2/ck/blocks.hpp"

// The declaration functions of the compiled sources (src/ck/CMakeLists.txt).
CKObjectDeclaration* FillBehaviorBinarySwitchDecl();

namespace reck2::ck {

namespace {

constexpr RealBlock RealBlockTable[] = {
    {"Logics/Behaviors/BinarySwitch.cpp", FillBehaviorBinarySwitchDecl},
};

}  // namespace

std::span<const RealBlock> real_blocks() {
    return RealBlockTable;
}

// CKGlobals.cpp CKGetPrototypeFromGuid: the creation function, then the
// declaration's GUID and compatible class on the prototype, and the prototype
// on the declaration.
std::optional<Declared> declare(const RealBlock& block) {
    Declared d;
    d.declaration.reset(block.fill());
    if (!d.declaration || !d.declaration->GetCreationFunction()) return std::nullopt;
    CKBehaviorPrototype* proto = nullptr;
    if (d.declaration->GetCreationFunction()(&proto) != CK_OK || !proto) return std::nullopt;
    d.prototype.reset(proto);
    proto->SetGuid(d.declaration->GetGuid());
    proto->SetApplyToClassID(d.declaration->GetCompatibleClassId());
    d.declaration->SetProto(proto);
    return d;
}

}  // namespace reck2::ck
