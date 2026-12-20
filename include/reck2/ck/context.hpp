#pragma once

// The handle layer's context (docs/impl/n1-handles.md H3, H4, H5).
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
// their state, one interpreter, the parameter types (CK's own, registered
// when the context is made) and the object table, which also owns the handle
// of each CK object the layer made. A handle reaches its entry the way CK
// reaches an object, by its CK_ID through its context
// (CKContext::GetObject). Whoever fills the module from outside (the oracle
// replay) also writes the object table; the context adds handles to its rows,
// and rows of its own for the objects it creates (H6: create_behavior and
// CKBehavior::InitFromPrototype), with CK_IDs from the VM's counter.
//
// The compiled blocks' prototypes (RealBlocks) are built when the context is
// made (H6). CK builds a prototype on its first use (CKGetPrototypeFromGuid);
// here it exists before any instance does, so a block's prototype function,
// which may fill tables its function reads (Test's), has always run first.
// The declaration and creation functions of the listed sources take no
// context and touch none (read in each source), so building them early
// changes nothing else.
//
// The field rule (n1-handles.md H5): the fields of a handle that the program
// decides are written from the entry when the handle is made and again at
// every sync, which whoever edits the module calls after the edit, as it calls
// Store::sync. They are m_ID, m_Name, m_ObjectFlags (the entry's program bits)
// and m_Context on every handle; m_Owner, m_ParamType and, on an input
// parameter, its source (m_OutSource or m_InShared, by the shared bit) on
// parameters. A pointer field points at the handle of the entry it names,
// made then if missing; an entry without a handle class or without a row
// (an operation, an IO, a world object) is NULL. State bits are never
// written to a handle (no publish): the IO active bit and the parameter
// disabled bit are read and written through the store by the non-inline
// members, and the blocks of this round use no inline member that touches
// them (the inline check, src/ck/CMakeLists.txt). check_fields compares every
// handle with its entry, so a state bit that does show up on a handle is a
// difference. A parameter's value stays in the store: m_Buffer and m_Size
// are not kept (no inline reader).

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "CKAll.h"
#include "reck2/ck/blocks.hpp"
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

    // The compiled blocks' declarations and prototypes, in RealBlocks order
    // (a row whose declaration fails is left out), and the one of a GUID
    // (nullptr for none).
    std::span<const Declared> prototypes() const { return prototypes_; }
    const Declared* prototype(CKGUID guid) const;

    // CKContext::CreateObject(CKCID_BEHAVIOR, name): a new behaviour (a
    // function block without a prototype, CKBehavior::CKBehavior), the next
    // CK_ID and its row, and its handle. nullptr when that CK_ID's row is
    // taken (a VM whose objects came from outside).
    CKBehavior* create_behavior(CKSTRING name);

    // CKBehavior::InitFromPrototype on `block`, after the member has checked
    // its arguments (behavior.cpp; `callback_mask` is the prototype's private
    // m_CallBackMask, which only CKBehavior may read). CK_OK, or the error
    // the member returns.
    CKERROR init_from_prototype(program::BehaviorId block, CKBehaviorPrototype& proto, CKDWORD callback_mask);

    // The callback mask a block bound from `import` copied
    // (InitFctPtrFromPrototype: BehaviorBlockData::m_CallbackMask), recorded
    // when a block of this context was built from it; std::nullopt for an
    // import no block was built from here.
    std::optional<CKDWORD> callback_mask(program::PrototypeId import) const;

    // The handle of an entry, made when first asked for, its fields written
    // (the field rule above). nullptr if the entry is not live, not of that
    // kind, or not the object table's entry of its CK_ID. param gives a
    // CKParameterOut or a CKParameterLocal by the entry's class.
    CKBehavior* behavior(program::BehaviorId entry);
    CKParameterIn* param_in(program::ParamInId entry);
    CKParameter* param(program::ParamId entry);

    // The field rule after an edit of the module: writes the fields of every
    // handle again from its entry.
    void sync();

    // Handles against their entries: the fields the rule writes, and the
    // class; every handle, or the handles of `entries` (an entry without a
    // handle is skipped). `first` names the first difference.
    struct FieldCheck {
        std::uint64_t checked = 0;
        std::uint64_t differing = 0;
        std::string first;
    };
    FieldCheck check_fields();
    FieldCheck check_fields(std::span<const program::Ref> entries);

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
    vm::Object* row_of(program::Ref entry);
    CKObject* handle(program::Ref entry);       // made if missing
    CKObject* existing(program::Ref entry);     // nullptr if missing
    void write_fields(program::Ref entry, CKObject& h);
    std::string differs(program::Ref entry, CKObject& h);
    void check_one(program::Ref entry, CKObject& h, FieldCheck& r);
    bool ids_free(std::size_t count) const;
    void add_object(program::Ref entry);

    vm::Vm vm_;
    std::unique_ptr<CKParameterManager> parameters_;
    std::vector<Declared> prototypes_;
    std::map<std::uint32_t, CKDWORD> callback_masks_;  // by prototype import number (never freed)
};

// The reCK2 context behind a CKContext (see the head comment).
Context& context_of(CKContext& context);

// CK's own parameter types into a VM's registry, in CK's order (types.cpp).
void add_builtin_types(value::TypeRegistry& types);

// The string function (CKParameterTypeDesc::StringFunction) of one of CK's
// own types; nullptr for a type that has none here (types.cpp: only the
// types whose defaults the compiled blocks give as text).
CK_PARAMETERSTRINGFUNCTION string_function(CKGUID type);

}  // namespace reck2::ck
