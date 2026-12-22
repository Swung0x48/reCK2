#pragma once

// The handle layer's context (docs/impl/n1-handles.md H3 to H7).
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
// parameters; m_In1, m_In2, m_Out, m_Owner and m_OperationGuid on an
// operation (H8; its binding, m_OperationFunction, is state the value module
// keeps, and no inline member reads it). A pointer field points at the handle
// of the entry it names, made then if missing; an entry without a handle
// class or without a row (an IO, a link, a world object) is NULL. State bits are never
// written to a handle (no publish): the IO active bit and the parameter
// disabled bit are read and written through the store by the non-inline
// members, and the blocks of this round use no inline member that touches
// them (the inline check, src/ck/CMakeLists.txt). check_fields compares every
// handle with its entry, so a state bit that does show up on a handle is a
// difference. A parameter's value stays in the store: m_Buffer and m_Size
// are not kept (no inline reader). A member that edits a field of the rule
// (CKParameterIn::SetType) syncs before it returns, because a block may read
// the field inline right after; one that edits nothing the rule writes
// (SetFunction, InitFctPtrFromGuid) does not.
//
// Functions and callbacks (H7). A block's function is a program::Kernel: the
// prototype's function of the block's GUID is named by a prototype import,
// any other function a block is given (CKBehavior::SetFunction) by a host
// number from the VM's counter, whose kernel the context registers
// (function_of maps both back to the CK function, as GetFunction answers).
// A callback is the prototype's (callback_of). Its mask and argument come
// with the binding (InitFctPtrFromPrototype copies them from the prototype
// into BehaviorBlockData): recorded per import when a block of this context
// is bound, by InitFromPrototype or InitFctPtrFromGuid, and
// read by call_callback through the block's binding. A block whose import
// no block of this context was bound from has no mask, so no message reaches
// its callback.
//
// The world (graph-bytecode.md 8.6; n2-world.md W3). The objects a block
// names by CK_ID that are not script entries (a behaviour's owner, a target,
// an object parameter's value) are outside the module: their rows are in the
// store's world area (state::World), and each has one handle here for its
// whole life (world_object), made when first asked for, of the C++ class its
// row's class decides (a plain CKBeObject; a 3D entity whose transform is
// the world area's entity record, W4; a group or a data array on its record,
// W5). A CK_ID the world area does not know
// is fatal, except while the world area holds no record at all: a trace
// without world records (round two's H9) gets a plain CKBeObject handle
// without a row for every such CK_ID. A world handle's own state is the
// messages it received last frame, which whoever drives the VM gives it
// (set_last_frame_messages), and its waiting count. The field rule writes
// m_ID, m_Name (pointing at the row's own string) and the display bits of
// m_ObjectFlags of a world handle with a row, when it is made and at every
// sync, which whoever writes the world area calls afterwards, as after an
// edit of the module; check_fields covers the entries' handles only.
//
// The frame time blocks read (CKBehaviorContext::DeltaTime) is the
// interpreter's (Interpreter::set_delta_time), written into the shared
// behaviour context before every block call; no clock is read.
//
// The managers (graph-bytecode.md 8.6; n2-world.md W6, W7): one table per
// context, by GUID (CKContext::RegisterNewManager, GetManagerByGuid), which
// every manager joins when it is made, as in CK. The context makes the
// parameter manager, the TT Toolbox time manager (the pinned TimeManager.cpp),
// an input manager that only answers IsKeyDown, from the key bytes fed into
// the world area, and a collision manager that only answers
// BoxBoxIntersection; in CK the plug-ins make the last three when the context
// starts. The time manager's two fields are the store's (state::TtTime):
// kernel writes them into the manager before every block call and reads them
// back after, so the manager is never their owner. Only TT_Timer and TT Get
// Time touch it, and neither calls another block, so a nested call cannot
// write back a stale pair.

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

class CollisionManager;
class InputManager;
class TtTimeManager;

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

    // The prototype's private m_CallBackMask and m_CallBackParam, which only
    // CKBehavior may read (behavior.cpp reads them for these members).
    struct Callback {
        CKDWORD mask = 0;
        void* arg = nullptr;
    };

    // CKBehavior::InitFromPrototype on `block`, after the member has checked
    // its arguments (behavior.cpp). CK_OK, or the error the member returns.
    CKERROR init_from_prototype(program::BehaviorId block, CKBehaviorPrototype& proto, Callback callback);

    // CKBehavior::InitFctPtrFromGuid on a function block after the member
    // has checked its arguments: the GUID, then the callback, mask and
    // argument, the behaviour flags and the function from `proto`
    // (program::init_fct_ptr_from_guid). CK_OK, or CKERR_INVALIDOBJECT.
    CKERROR init_fct_ptr(program::BehaviorId block, CKBehaviorPrototype& proto, Callback callback);

    // The callback mask a block bound from `import` copied
    // (BehaviorBlockData::m_CallbackMask), recorded when a block of this
    // context was bound from it; std::nullopt for an import no block was
    // bound from here.
    std::optional<CKDWORD> callback_mask(program::PrototypeId import) const;

    // CKBehavior::SetFunction's argument as the program names it (see the
    // head comment); a function first given here gets a host number and its
    // kernel. No function or no block: an empty Kernel.
    program::Kernel kernel_for(program::BehaviorId block, CKBEHAVIORFCT function);
    // The CK function and callback a program::Kernel names; nullptr for none
    // (an empty Kernel, a host number this context did not hand out, a
    // prototype this build does not compile).
    CKBEHAVIORFCT function_of(program::Kernel k) const;
    CKBEHAVIORCALLBACKFCT callback_of(program::Kernel k) const;

    // CKBehavior::CallCallbackFunction on `block` (CKBehavior.cpp): CK_OK
    // unless the block has a callback whose mask, from its binding, has the
    // message's bit; else the callback's return, with the shared behaviour
    // context's CallbackArg, CallbackMessage and Behavior set first.
    int call_callback(program::BehaviorId block, CKDWORD message);

    // CKParameterIn::SetType on `in` (state::set_param_in_type with the GUID
    // of type index `type`, GUID 0 for an index the manager does not have),
    // then Store::sync and the field rule.
    void set_param_in_type(program::ParamInId in, CKParameterType type, bool update_source, CKSTRING new_name);
    // CKParameter::SetType on `p`: nothing for a type index the manager does
    // not have; else state::set_param_type, then Store::sync and the field
    // rule.
    void set_param_type(program::ParamId p, CKParameterType type);
    // CKObject::SetName on `entry` (program::set_name), then the field rule.
    void set_name(program::Ref entry, CKSTRING name, bool shared);

    // CKContext::GetObject (graph-bytecode.md 8.6): nullptr for 0; the
    // handle of a script entry (fatal for an entry without a handle class, an
    // IO or a link); else world_object.
    CKObject* object(CK_ID id);
    // The world object of a CK_ID (see the head comment): nullptr for 0, for
    // a CK_ID the object table gives an entry and for one known absent; its
    // handle when known; fatal when unknown, unless the world area is empty.
    CKBeObject* world_object(CK_ID id);
    // CKMessageManager's delivery to `owner`'s world object: the messages it
    // received last frame are now new ones of `types`, in that order.
    void set_last_frame_messages(CK_ID owner, std::span<const CKMessageType> types);

    // The handle of an entry, made when first asked for, its fields written
    // (the field rule above). nullptr if the entry is not live, not of that
    // kind, or not the object table's entry of its CK_ID. param gives a
    // CKParameterOut or a CKParameterLocal by the entry's class.
    CKBehavior* behavior(program::BehaviorId entry);
    CKParameterIn* param_in(program::ParamInId entry);
    CKParameter* param(program::ParamId entry);

    // The field rule after an edit of the module or the world area: writes
    // the fields of every handle again from its entry or its world row.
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

    // Parameter operations (H8), for CKParameterManager: RegisterOperationType
    // (the code, -1 for a refused one), RegisterOperationFunction (the
    // function goes into the VM's registry through operation_kernel; CK_OK, or
    // CKERR_INVALIDOPERATION for an operation type not registered) and the CK
    // function a registry number names (nullptr for none, or for a function
    // the host gave the registry, such as the replay's playback).
    CKOperationType add_operation_type(CKGUID operation, CKSTRING name);
    CKERROR add_operation_function(CKGUID operation, CKGUID res, CKGUID p1, CKGUID p2, CK_PARAMETEROPERATION fn);
    CK_PARAMETEROPERATION operation_of(std::uint32_t number) const;

    // A block function as a kernel (CKBehavior::ExecuteFunction): the shared
    // behaviour context m_BehaviorContext gets the executing block's handle,
    // left there after the call as CK leaves it, and the function runs with
    // it. Without a function, or for a block without a handle, the kernel
    // gives CKBR_GENERICERROR, as CK does for a block without a function.
    interp::KernelFn kernel(CKBEHAVIORFCT function);

    // The manager table (see the head comment): CKContext::RegisterNewManager
    // after its NULL check (false, and the table keeps the first, for a GUID
    // already there) and GetManagerByGuid (nullptr for none).
    bool add_manager(CKBaseManager& manager);
    CKBaseManager* manager(CKGUID guid) const;

private:
    vm::Object* row_of(program::Ref entry);
    CKObject* handle(program::Ref entry);       // made if missing
    CKObject* existing(program::Ref entry);     // nullptr if missing
    void write_fields(program::Ref entry, CKObject& h);
    std::string differs(program::Ref entry, CKObject& h);
    void check_one(program::Ref entry, CKObject& h, FieldCheck& r);
    bool ids_free(std::size_t count) const;
    void add_object(program::Ref entry);

    // The world handles by CK_ID, made when first asked for, never freed, with
    // the handle class each was made as.
    enum class HandleClass { None, Plain, Entity, Group, Array };
    struct WorldHandleSlot {
        HandleClass kind = HandleClass::None;
        std::unique_ptr<CKBeObject> object;
    };
    static HandleClass handle_class(const program::ClassHierarchy& classes, std::uint32_t cid);

    vm::Vm vm_;
    std::unique_ptr<CKParameterManager> parameters_;
    std::vector<Declared> prototypes_;
    std::map<std::uint32_t, Callback> callbacks_;      // by prototype import number (never freed)
    std::map<std::uint32_t, CKBEHAVIORFCT> hosts_;     // host number -> the function it names
    struct OperationType {
        CKGUID guid;
        std::string name;
    };
    std::vector<OperationType> operation_types_;                // by code
    std::map<std::uint32_t, CK_PARAMETEROPERATION> operations_;  // registry number -> the CK function
    std::map<CK_ID, WorldHandleSlot> world_;  // by CK_ID
    std::map<CKGUID, CKBaseManager*> managers_;  // by GUID; none owned
    std::unique_ptr<TtTimeManager> tt_time_;
    std::unique_ptr<InputManager> input_;
    std::unique_ptr<CollisionManager> collision_;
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
