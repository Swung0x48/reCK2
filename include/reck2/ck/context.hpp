#pragma once

// The world the script classes run in here, a stand-in for the rest of CK2:
// the context, the parameter manager with CK's types and operations, the
// managers and world objects the compiled blocks ask for. It is there so that
// unchanged blocks and the classes can run on a recorded trace without an
// engine; a product takes the other CK2 implementation for all of it.
//
// The script classes themselves are reCK2's own (sdk/ck, src/classes) and use
// this only through CK's API. Their program and state (own::Engine) hang on
// the behaviour manager; the VM (reck2::vm::Vm) with the interpreter and the
// compiled code stands on the same.
//
// Context is a class derived from CKContext, which has no virtual functions,
// so the two are converted with static_cast only (context_of); every
// CKContext of a reCK2 build comes from CKCreateContext.
//
// Objects. The VM's object table owns every script object, by CK_ID. An object
// a class asks for (CreateObject) gets the next CK_ID and a row; whoever fills
// the module from outside (the oracle replay) writes rows without an object,
// and sync makes those. sync also tells every object what such an edit
// changed: where its entry and state lie, its type, name and common flags, the
// function of a block and of an operation. An edit through the classes needs
// no sync.
//
// The compiled blocks' declarations and prototypes (RealBlocks) are made once
// for the process, as CK's plug-ins are; their declaration and creation
// functions take no context.
//
// A function that no prototype declares (CKBehavior::SetFunction) has a number
// of the engine in the module (own::Engine::number); the context registers its
// kernel after the call that gave it.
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
// (set_last_frame_messages), and its waiting count. m_ID, m_Name (pointing at
// the row's own string) and the display bits of m_ObjectFlags of a world
// handle with a row are written when it is made and at every sync, which
// whoever writes the world area calls afterwards, as after an edit of the
// module.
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
#include <functional>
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
    static std::span<const Declared> prototypes();
    static const Declared* prototype(CKGUID guid);

    // CKContext::CreateObject for the script classes: the next free CK_ID, its
    // row and its object.
    CKObject* create(CK_CLASSID cid, CKSTRING name, bool dynamic);
    // CKContext::DestroyObject: the entry with what goes with it (program::
    // destroy), then the objects of all that went.
    CKERROR destroy(CKObject* object, bool notify);
    // The CK_ID of an object under construction: the one of the row it is made
    // for, else the next free one.
    CK_ID take_id();

    // The callback mask a block bound from `import` has: its prototype's;
    // std::nullopt for a prototype this build does not compile.
    static std::optional<CKDWORD> callback_mask(const program::Prototype* import);
    // The CK function a program::Kernel names; nullptr for none (an empty
    // Kernel, a host number of the trace, a prototype this build does not
    // compile).
    CKBEHAVIORFCT function_of(program::Kernel k) const;

    // CKContext::GetObject (graph-bytecode.md 8.6): nullptr for 0; the
    // object of a script entry; else world_object.
    CKObject* object(CK_ID id);
    // The world object of a CK_ID (see the head comment): nullptr for 0, for
    // a CK_ID the object table gives an entry and for one known absent; its
    // handle when known; fatal when unknown, unless the world area is empty.
    CKBeObject* world_object(CK_ID id);
    // The scripts of a world object, in order: CKBeObject's list, which GetScript and GetScriptCount answer from. And the
    // object of one; nullptr when it is gone.
    void set_scripts(CK_ID object, std::vector<CK_ID> scripts);
    const std::vector<CK_ID>& scripts(CK_ID object) const;
    CKObject* script_object(CK_ID id) const;
    // CKBehavior::Activate from outside a script phase, with the VM level again after it.
    void activate(program::BehaviorId script, bool active, bool reset);
    // CKMessageManager's delivery to `owner`'s world object: the messages it
    // received last frame are now new ones of `types`, in that order.
    void set_last_frame_messages(CK_ID owner, std::span<const CKMessageType> types);

    // CKContext::GetObjectsListByClassID: the objects of exactly this class, by CK_ID, until the next call for it.
    std::vector<CK_ID>& objects_of(CK_CLASSID cid);

    // The object of an entry; nullptr if the entry is not live or has none yet.
    CKBehavior* behavior(program::BehaviorId entry) const;
    CKParameterIn* param_in(program::ParamInId entry) const;
    CKParameter* param(program::ParamId entry) const;

    // After an edit of the module or the world area that did not come through
    // the classes (see the head comment).
    void sync();

    // Every object against its entry: class, CK_ID, name, type, flags and the
    // place of its state; all, or those of `entries`. `first` names the first
    // difference.
    struct FieldCheck {
        std::uint64_t checked = 0;
        std::uint64_t differing = 0;
        std::string first;
    };
    FieldCheck check_fields();
    FieldCheck check_fields(std::span<const program::Ref> entries);

    // The entry `object` stands for; none for a world object.
    std::optional<program::Ref> entry_of(CKObject& object) const;

    // Parameter operations (H8), for CKParameterManager: RegisterOperationType
    // (the code, -1 for a refused one), RegisterOperationFunction (the
    // function goes into the VM's registry through operation_kernel; CK_OK, or
    // CKERR_INVALIDOPERATION for an operation type not registered) and the CK
    // function a registry number names (nullptr for none, or for a function
    // the host gave the registry, such as the replay's playback).
    CKOperationType add_operation_type(CKGUID operation, CKSTRING name);
    CKERROR add_operation_function(CKGUID operation, CKGUID res, CKGUID p1, CKGUID p2, CK_PARAMETEROPERATION fn);
    CK_PARAMETEROPERATION operation_of(std::uint32_t number) const;
    // The name of an operation type; nullptr for one not registered.
    CKSTRING operation_name(CKGUID operation);

    // A block function as a kernel (CKBehavior::ExecuteFunction): the shared
    // behaviour context m_BehaviorContext gets the executing block's object,
    // left there after the call as CK leaves it, and the function runs with
    // it. Without a function, or for a block without an object, the kernel
    // gives CKBR_GENERICERROR, as CK does for a block without a function.
    interp::KernelFn kernel(std::function<int(const CKBehaviorContext&)> function);

    // The manager table (see the head comment): CKContext::RegisterNewManager
    // after its NULL check (false, and the table keeps the first, for a GUID
    // already there) and GetManagerByGuid (nullptr for none).
    bool add_manager(CKBaseManager& manager);
    CKBaseManager* manager(CKGUID guid) const;

private:
    void tell(program::Ref entry, CKObject& o);  // sync, one object
    std::string differs(program::Ref entry, CKObject& o) const;
    void check_one(program::Ref entry, CKObject& o, FieldCheck& r) const;
    void register_functions();  // the kernels of new numbers of the engine

    // The world handles by CK_ID, made when first asked for, never freed, with
    // the handle class each was made as.
    enum class HandleClass { None, Plain, Entity, Group, Array };
    struct WorldHandleSlot {
        HandleClass kind = HandleClass::None;
        std::unique_ptr<CKBeObject> object;
    };
    static HandleClass handle_class(const program::ClassHierarchy& classes, std::uint32_t cid);

    // First, so that it goes last: every object needs the behaviour manager's
    // engine, and the VM's object table holds the script objects.
    std::map<CKGUID, CKBaseManager*> managers_;  // by GUID; none owned
    std::unique_ptr<CKBehaviorManager> behaviors_;
    std::unique_ptr<CKParameterManager> parameters_;
    vm::Vm vm_;
    class Runner;  // own::ScriptRunner: CKBehavior::Execute on the VM
    std::unique_ptr<Runner> runner_;
    std::map<CK_ID, std::vector<CK_ID>> scripts_;  // by object
    CK_ID given_id_ = 0;                    // for the object under construction; 0: a new one
    std::uint32_t registered_ = 0;          // numbers of the engine that have their kernel
    struct OperationType {
        CKGUID guid;
        std::string name;
    };
    std::vector<OperationType> operation_types_;                // by code
    std::map<std::uint32_t, CK_PARAMETEROPERATION> operations_;  // registry number -> the CK function
    std::map<CK_ID, WorldHandleSlot> world_;  // by CK_ID
    std::map<CK_CLASSID, std::vector<CK_ID>> class_lists_;  // what objects_of gave
    std::unique_ptr<TtTimeManager> tt_time_;
    std::unique_ptr<InputManager> input_;
    std::unique_ptr<CollisionManager> collision_;
};

// The reCK2 context behind a CKContext (see the head comment).
Context& context_of(CKContext& context);

// CK's own parameter types into a VM's registry, in CK's order (types.cpp).
void add_builtin_types(value::TypeRegistry& types);

// The parameter type of a CK class (CKClassDesc::Parameter); the zero GUID for
// a class without one.
CKGUID class_type_guid(CK_CLASSID cid);

// The string function (CKParameterTypeDesc::StringFunction) of one of CK's
// own types; nullptr for a type that has none here (types.cpp: only the
// types whose defaults the compiled blocks give as text).
CK_PARAMETERSTRINGFUNCTION string_function(CKGUID type);

}  // namespace reck2::ck
