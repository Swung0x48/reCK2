#pragma once

// Parameter types and parameter operations, as a VM registers them with its
// parameter manager (CKParameterManager in Ballanced's CK2). One TypeRegistry
// per VM; nothing here is global. This round only needs registration: the CK
// types themselves are filled in by the caller.
//
// Spec: docs/spec/graph-bytecode.md section 8.3.

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "reck2/program/classes.hpp"
#include "reck2/program/ids.hpp"
#include "reck2/state/store.hpp"

namespace reck2::value {

class Values;

// CKPGUID_NONE (CKEnums.h). An operation input of this type needs no source
// (CKParameterOperation::DoOperation).
inline constexpr program::Guid GuidNone{0x1cb10760, 0x419f50c5};

// How CopyValue copies a value into a parameter of this type
// (CKParameterTypeDesc::CopyFunction; the copiers are in
// CKCallbackFunctions.cpp).
enum class CopyKind : std::uint8_t {
    SetValue,  // CK_ParameterCopier_SetValue: dest->SetValue(src bytes, src size); CK's default
               // when a type has neither a CopyFunction nor a SaveLoadFunction
    Dword,     // CK_ParameterCopier_Dword: the first four bytes (float, int, bool, enums, objects)
    Memcpy,    // CK_ParameterCopier_Memcpy: dest-size bytes (vectors, matrices, colours)
    Nope,      // CK_ParameterCopier_Nope: nothing (pointer)
    Custom,    // TypeDesc::custom_copy (struct, collection, curve, dependencies, state chunk and
               // save/load copiers; CK gives a type with a SaveLoadFunction and no CopyFunction
               // the save/load copier, RegisterParameterType)
};

// A copier for CopyKind::Custom: copies `src` into `dest`.
using CopyFn = std::function<void(Values& v, program::ParamId dest, program::ParamId src)>;

// CKParameterTypeDesc, the fields the value rules use, and its name and
// flags (what the handle layer's CKParameterTypeDesc and the oracle's type
// lines carry).
struct TypeDesc {
    program::Guid guid;
    program::Guid derived_from;  // DerivedFrom; zero for none
    std::uint32_t default_size = 0;  // DefaultSize: a new parameter has this many zero bytes
    CopyKind copy = CopyKind::SetValue;
    CopyFn custom_copy;
    std::uint32_t class_id = 0;  // Cid: the CK class of an object type, 0 for none
    std::string name{};          // TypeName
    std::uint32_t flags = 0;     // dwFlags (CK_PARAMETERTYPE_FLAGS)
};

// What CKParameter::SetType does to a parameter whose type changes
// (TypeRegistry::retype).
enum class Retype : std::uint8_t {
    None,   // the new type is not registered, or is the old one: SetType returns, the type stays
    Keep,   // the type changes and the value stays (the compatible path)
    Reset,  // the type changes and the value becomes the new type's initial value
};

// CK_PARAMETEROPERATION: computes `out` from `in1` and `in2`. It reads its
// inputs itself, through Values: CK's operation functions read
// GetRealSource()->GetReadDataPtr(TRUE), so a chain of operations runs
// recursively (docs/notes/ck-scheduling.md section 3; in the reference tree,
// BuildingBlocks/Grids/Grids.cpp LayerTypeGetLayerByNameString reads
// p1->GetReadDataPtr() and writes res->SetValue). Any handle may be empty.
// Host state goes into the captures.
using OperationFn =
    std::function<void(Values& v, program::ParamId out, program::ParamInId in1, program::ParamInId in2)>;

class TypeRegistry {
public:
    // CKParameterManager::RegisterParameterType. False when the GUID is
    // already registered, as CK refuses it, and when the new type would end a
    // derivation cycle (CK's IsDerivedFromIntern would recurse forever on one).
    bool add_type(TypeDesc desc);
    // The registered type, nullptr when the GUID is not registered.
    const TypeDesc* type(program::Guid guid) const;

    // CK's type index (CKParameterType): the registration order, as
    // RegisterParameterType takes the next slot when none was freed (nothing
    // is unregistered here). index_of is CKParameterManager::
    // ParameterGuidToType, -1 for an unregistered GUID; type_at is nullptr
    // out of range.
    std::int32_t index_of(program::Guid guid) const;
    const TypeDesc* type_at(std::int32_t index) const;
    std::int32_t count() const { return static_cast<std::int32_t>(order_.size()); }

    // CKParameterManager::IsDerivedFrom by GUID: equal types, or `parent` is
    // on the DerivedFrom chain of `child`. Two unregistered GUIDs are the same
    // type (both are index -1 in CK).
    bool is_derived_from(program::Guid child, program::Guid parent) const;
    // CKParameterManager::IsTypeCompatible: one is derived from the other.
    bool is_compatible(program::Guid a, program::Guid b) const;

    // The GUID a parameter of `type` reports (CKParameter::GetGUID,
    // CKParameterIn::GetGUID): the type's GUID, zero when it is not
    // registered (m_ParamType is NULL then).
    program::Guid reported(program::Guid type) const;

    // The value a new parameter of `type` starts with (CKParameter's
    // constructor): default_size zero bytes; empty for an unregistered type.
    // CreateDefaultFunction is not modelled. Fits state::ParamInit.
    state::InitialValue initial_value(program::Guid type) const;

    // CKParameter::SetType from type `from` to type `to`, followed step by
    // step (CKParameter.cpp): an unregistered `to`, or the same type, changes
    // nothing; a registered `from` that is derived from `to` or the other way
    // round (DerivationMask, both directions), and whose class is 0 or a
    // child of `to`'s class (CKIsChildClassOf), keeps the value; anything
    // else, an unregistered `from` included, resets it. CreateDefaultFunction
    // and DeleteFunction are not modelled: every type counts as having
    // neither, which is the condition of the compatible path.
    Retype retype(program::Guid from, program::Guid to, const program::ClassHierarchy& classes) const;

    // CKParameterManager::RegisterOperationFunction, without the separate
    // RegisterOperationType step: registers (or replaces) the function for an
    // operation and the result and input types, and returns its number (never
    // 0; each call gives the next one). A function the key named before stays
    // at its number, so an operation bound to it still runs it, as an
    // operation CK bound keeps the pointer it took (CKParameterOperation::
    // Update).
    std::uint32_t add_operation(program::Guid operation, program::Guid res, program::Guid p1, program::Guid p2,
                                OperationFn fn);
    // CKParameterManager::GetOperationFunction: the number of the exact
    // entry, then of the parent-type fallbacks in CK's order; 0 when none
    // matches.
    std::uint32_t find_operation(program::Guid operation, program::Guid res, program::Guid p1,
                                 program::Guid p2) const;
    // A function no operation is registered with, for a host to bind an
    // operation to itself (the oracle replay's playback); its number.
    std::uint32_t add_function(OperationFn fn);
    // The function a number names; nullptr for 0, an unknown number or an
    // empty function.
    const OperationFn* operation_function(std::uint32_t number) const;

private:
    using GuidKey = std::uint64_t;
    static GuidKey key(program::Guid g) { return (std::uint64_t{g.d1} << 32) | g.d2; }
    std::optional<program::Guid> parent(program::Guid type) const;

    std::map<GuidKey, TypeDesc> types_;
    std::vector<GuidKey> order_;  // by type index
    std::map<std::tuple<GuidKey, GuidKey, GuidKey, GuidKey>, std::uint32_t> operations_;  // -> number
    std::deque<OperationFn> functions_;  // by number - 1; grown only at the end
};

}  // namespace reck2::value
