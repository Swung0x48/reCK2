#pragma once

// Parameter value semantics (docs/notes/ck-scheduling.md section 3; spec
// docs/spec/graph-bytecode.md section 8.3): reading through the source chain,
// pull evaluation of parameter operations, writes with and without
// propagation. Each function is one CK method and follows Ballanced's CK2;
// the comments in values.cpp name the file and function.
//
// A Values works on one program module, one state store and one type
// registry, all owned by the caller (one VM). It holds no state of its own
// beyond the calls in progress.
//
// What CK leaves undefined is defined here, and listed in the spec:
// - a parameter without state in the store (the store was not synced with
//   the edit that created it; a parameter outside every walk has state):
//   reads give nothing, writes are refused with NotInitialized and do not
//   change it; CopyValue still evaluates a source flagged as an operation
//   output first, in CK's order (IsCompatibleWith, Update, copy function);
// - a cycle of destinations or of operations (CK recurses until the stack
//   overflows): a DataChanged of a parameter, or a DoOperation of an
//   operation, already in progress further up does nothing (DoOperation
//   gives NotInitialized);
// - a change to an output's destination list during its DataChanged (CK's
//   iterator dangles: XSArray reallocates on every insert and remove): the
//   list is read by position at every step, so an appended destination is
//   visited and a removal shifts the rest;
// - a copier that would read past the end of a short source: Memcpy copies
//   only the bytes both values have; Dword copies nothing when either side
//   is under four bytes;
// - GetValue into a buffer shorter than the value (CK writes past its end):
//   refused with InvalidParameter;
// - a shared chain or a direct source that reaches a stale handle (CK clears
//   references when it deletes an object): no source;
// - IsDerivedFrom with a registered child and an unregistered parent (CK
//   reads bit -1 of the derivation mask): not derived;
// - SetValue with a new size and no data: the new bytes are zero (CK leaves
//   them uninitialised);
// - CopyValue into a parameter of an unregistered type (CK calls a NULL copy
//   function): refused with InvalidParameterType, after evaluating a flagged
//   source as above.

#include <cstdint>
#include <span>
#include <vector>

#include "reck2/program/ids.hpp"
#include "reck2/program/program.hpp"
#include "reck2/state/store.hpp"
#include "reck2/value/types.hpp"

namespace reck2::value {

// The CKERROR codes these calls return (CKError.h).
enum class Result : std::int32_t {
    Ok = 0,                     // CK_OK
    InvalidParameter = -1,      // CKERR_INVALIDPARAMETER
    InvalidParameterType = -2,  // CKERR_INVALIDPARAMETERTYPE
    NotInitialized = -24,       // CKERR_NOTINITIALIZED
};

class Values {
public:
    Values(const program::Module& m, state::Store& store, const TypeRegistry& types)
        : m_(m), store_(store), types_(types) {}

    // For copiers and operation functions that write raw bytes.
    state::Store& store() { return store_; }
    const state::Store& store() const { return store_; }

    // CKParameterIn::GetRealSource: the direct source, or the end of the
    // shared-input chain. Empty when there is none, the chain has a cycle or
    // reaches an empty or stale handle.
    program::ParamId real_source(program::ParamInId in) const;

    // CKParameterIn::GetReadDataPtr: the real source's bytes, read with
    // update (an operation output is evaluated first). Empty for none: no
    // source, no state, or an empty value (CK's NULL buffer).
    std::span<const std::uint8_t> read(program::ParamInId in);
    // CKParameter(Out)::GetReadDataPtr(update). Only an output parameter
    // flagged as an operation output evaluates, and only with update.
    std::span<const std::uint8_t> read(program::ParamId p, bool update = true);

    // CKParameterIn::GetValue and CKParameter(Out)::GetValue: copy the value
    // into `buf`. NotInitialized without a source or with an empty value;
    // InvalidParameter when `buf` is shorter than the value (CK overruns).
    Result get_value(program::ParamInId in, std::span<std::uint8_t> buf);
    Result get_value(program::ParamId p, std::span<std::uint8_t> buf, bool update = true);

    // CKParameter(Local)::GetWriteDataPtr: the bytes to write in place, no
    // propagation. Empty for a "myself" local, which refuses, and for an
    // empty value.
    std::span<std::uint8_t> write_ptr(program::ParamId p);

    // CKParameter(Out, Local)::SetValue(buf, size), with CK's arguments:
    // `size` > 0 and different from the current size reallocates to `size`
    // bytes; otherwise the current size stays and that many bytes are read
    // from `buf`. A null `buf` copies nothing. An output parameter then
    // propagates to its destinations (DataChanged); a local does not. A
    // "myself" local refuses (InvalidParameter).
    Result set_value(program::ParamId p, const std::uint8_t* buf, std::int32_t size);

    // CKParameter(Out, Local)::CopyValue(src, update): checks, evaluates `src`
    // first when `update` and it is an operation output, copies with the
    // destination type's copier, then an output parameter propagates.
    Result copy_value(program::ParamId dest, program::ParamId src, bool update = true);

    // CKParameterOut::DataChanged: CopyValue(this, FALSE) into each
    // destination, in list order; empty and stale entries are skipped.
    void data_changed(program::ParamId out);

    // CKParameterOut::Update: evaluates the operation that owns `out`, if any.
    void update(program::ParamId out);

    // The lookup of CKParameterOperation::Update: binds `op` to the function
    // the registry has for its operation GUID and the current types of its
    // three parameters (state::OperationState), or to none. CK calls Update
    // at load (CKBehavior::HierarchyPostLoad) and in Reconstruct; the binding
    // then stays until the next Update, whatever happens to the types or the
    // registry. False when `op` has no state.
    bool bind(program::OperationId op);

    // CKParameterOperation::DoOperation, with the function `op` is bound to.
    Result evaluate(program::OperationId op);

private:
    bool enter(program::Ref entry);  // false when `entry` is already in progress: a cycle
    bool is_myself_local(const program::Param& p) const;
    void copy_bytes(const TypeDesc& t, program::ParamId dest, program::ParamId src);

    const program::Module& m_;
    state::Store& store_;
    const TypeRegistry& types_;
    std::vector<program::Ref> active_;  // DataChanged and DoOperation calls in progress
};

}  // namespace reck2::value
