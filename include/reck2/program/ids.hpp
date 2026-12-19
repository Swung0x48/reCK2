#pragma once

// Entry numbering of a program module (docs/spec/graph-bytecode.md section 3):
// every entry has a u32 number, unique in its module across all kinds, and a
// generation that grows when a number is reused, so a handle to a removed entry
// never reaches the entry that took its number.

#include <cstddef>
#include <cstdint>

namespace reck2::program {

enum class Kind : std::uint8_t {
    Behavior,   // graph or function block (CKBehavior)
    Io,         // behaviour input or output (CKBehaviorIO)
    Link,       // CKBehaviorLink
    ParamIn,    // CKParameterIn
    Param,      // output or local parameter (CKParameterOut, CKParameterLocal)
    Operation,  // CKParameterOperation
    Prototype,  // prototype import: GUID + version
};

inline constexpr std::size_t KindCount = static_cast<std::size_t>(Kind::Prototype) + 1;

inline constexpr std::uint32_t NoIndex = 0xFFFFFFFFu;

// A handle to an entry of any kind. The module tells the kind.
struct Ref {
    std::uint32_t index = NoIndex;
    std::uint32_t generation = 0;

    explicit operator bool() const { return index != NoIndex; }
    bool operator==(const Ref&) const = default;
};

// A handle to an entry of kind K.
template <Kind K>
struct Id {
    std::uint32_t index = NoIndex;
    std::uint32_t generation = 0;

    explicit operator bool() const { return index != NoIndex; }
    bool operator==(const Id&) const = default;
    operator Ref() const { return Ref{index, generation}; }
};

using BehaviorId = Id<Kind::Behavior>;
using IoId = Id<Kind::Io>;
using LinkId = Id<Kind::Link>;
using ParamInId = Id<Kind::ParamIn>;
using ParamId = Id<Kind::Param>;
using OperationId = Id<Kind::Operation>;
using PrototypeId = Id<Kind::Prototype>;

// CKGUID: two 32-bit words.
struct Guid {
    std::uint32_t d1 = 0;
    std::uint32_t d2 = 0;

    bool operator==(const Guid&) const = default;
};

}  // namespace reck2::program
