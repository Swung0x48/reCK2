#pragma once

// The handle layer's context (docs/impl/n1-handles.md H3, H4).
//
// The CK classes are the Ballanced headers' own, in the global namespace; the
// handle layer defines their member functions (src/ck). A header class cannot
// gain members, so everything reCK2 keeps lives in a class of its own derived
// from CKContext: CKCreateContext allocates a reck2::ck::Context and
// CKCloseContext deletes it. CKContext has no virtual functions, so the two
// are converted with static_cast only (context_of); every CKContext of a
// reCK2 build comes from CKCreateContext.
//
// One context is one VM (reck2::vm::Vm): the module the entries live in,
// their state, one interpreter and the object table, which also owns the
// handle of each CK object the layer made. A handle reaches its entry the way
// CK reaches an object, by its CK_ID through its context
// (CKContext::GetObject): m_ID and m_Context are true from the handle's
// creation, and so is m_Name. Whoever fills the module (the oracle replay
// until H6) also writes the object table; the context only adds handles to
// its rows.

#include <optional>

#include "CKAll.h"
#include "reck2/interp/kernel.hpp"
#include "reck2/program/program.hpp"
#include "reck2/vm/vm.hpp"

namespace reck2::ck {

class Context : public CKContext {
public:
    Context(WIN_HANDLE window, int render_engine, CKDWORD flags);
    ~Context();
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;

    vm::Vm& vm() { return vm_; }

    // The handle of the behaviour entry `entry`, made when first asked for,
    // with the entry's CK_ID and name. nullptr if the entry is not a live
    // behaviour or not the object table's entry of its CK_ID.
    CKBehavior* behavior(program::BehaviorId entry);

    // The entry `handle` stands for: the one in its CK_ID's row, when the row
    // owns this very handle.
    std::optional<program::Ref> entry_of(const CKObject& handle) const;

    // A block function as a kernel (CKBehavior::ExecuteFunction): the shared
    // behaviour context m_BehaviorContext gets the executing block's handle,
    // left there after the call as CK leaves it, and the function runs with
    // it. Without a function, or for a block without a handle, the kernel
    // gives CKBR_GENERICERROR, as CK does for a block without a function.
    interp::KernelFn kernel(CKBEHAVIORFCT function);

private:
    vm::Vm vm_;
};

// The reCK2 context behind a CKContext (see the head comment).
Context& context_of(CKContext& context);

// The entry a handle stands for, through its own m_Context and m_ID.
std::optional<program::Ref> entry_of(CKObject& handle);

}  // namespace reck2::ck
