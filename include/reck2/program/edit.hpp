#pragma once

// Edit operations on a program module (docs/spec/graph-bytecode.md section 6).
//
// Each function mirrors one CK method of Ballanced's CK2 and leaves the program
// as that method leaves the CK objects: the same lists in the same order
// (re-sorting included), the same side effects on other entries, the same
// refusals. The CK method is named in the comment of each function. Where a
// refusal or a side effect needs knowledge the program does not hold, the
// function says so:
//
// - parameter type compatibility (CKParameterManager::IsDerivedFrom and the
//   type's class) for SetDirectSource, ShareSourceWith and AddDestination, and
//   whether a type GUID is registered at all: the caller checks before calling;
// - behaviour callbacks (CKM_BEHAVIORATTACH / DETACH in SetOwner and deletion),
//   and one that refuses and makes CK roll back: the caller's;
// - state: parameter values (the reset by SetType, the CK_ID a "myself" local
//   holds) and the link and delayed-list state that AddSubBehaviorLink and
//   RemoveSubBehaviorLink change (state/edits.hpp);
// - scenes: world operations.
//
// Making a behaviour from its prototype, rebuilding an operation and copying
// are the script classes' own (src/classes): they make objects.
//
// A successful edit raises the structure version of every root it touched
// once (Module::touch); a refused edit changes nothing. A whole-word flag write
// counts as an edit only when it changes a program bit; SetOwner and
// SetSubBehaviorOwner always count.
//
// A stale handle in a list is CK's dangling pointer, which is not NULL: the
// positional removes and replaces take it out and return it, as CK does.

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "reck2/program/program.hpp"

namespace reck2::program {

// CKPGUID_BEOBJECT (CKEnums.h): the type of a "myself" local whose owner has
// no object.
inline constexpr Guid ParamTypeBeObject{0x71d80779, 0x402f42f3};

// CK_BEHAVIOR_TYPE (CKEnums.h).
enum class BehaviorType : std::uint8_t { Base, Script, Behavior };

enum class IoDirection : std::uint8_t { In, Out };

// What init_fct_ptr_from_prototype reads of a CKBehaviorPrototype.
struct PrototypeDesc {
    std::uint32_t behavior_flags = 0;  // GetBehaviorFlags
    bool has_function = false;         // GetFunction() != NULL
    bool has_callback = false;         // m_CallbackFctPtr != NULL
};

// A batch: every root touched between construction and destruction gets one
// version increase (graph-bytecode.md section 6). Batches nest.
class Batch {
public:
    explicit Batch(Module& m) : m_(m) { m_.begin_batch(); }
    ~Batch() { m_.end_batch(); }
    Batch(const Batch&) = delete;
    Batch& operator=(const Batch&) = delete;

private:
    Module& m_;
};

// --------------------------------------------------------------- any entry

// Module::touch for the root of any entry.
void touch_entry(Module& m, Ref entry);

// CKObject::SetName on any entry (CKObject.cpp): the name becomes `name`,
// shared (NAMESHARED) or a copy of its own; a NULL name clears NAMESHARED.
// False for a stale handle.
bool set_name(Module& m, Ref entry, NameView name, bool shared);

// CKObject::ModifyObjectFlags on any entry: the bits of `mask` in its flag word become those of `bits`.
bool set_object_flags(Module& m, Ref entry, std::uint32_t mask, std::uint32_t bits);

// ---------------------------------------------------------------- behaviour

// block.add / block.remove: CKBehavior::AddSubBehavior, RemoveSubBehavior.
bool add_sub_behavior(Module& m, BehaviorId graph, BehaviorId child);
// block.set_parent: CKBehavior::SetParent; no list and no owner changes.
bool set_parent(Module& m, BehaviorId b, BehaviorId parent);
// Its last part: lists a child that has its parent and owner already, whatever its class; whoever gave it those has
// asked for the class.
void list_sub_behavior(Module& m, BehaviorId graph, BehaviorId child);
BehaviorId remove_sub_behavior(Module& m, BehaviorId graph, std::size_t pos);
BehaviorId remove_sub_behavior(Module& m, BehaviorId graph, BehaviorId child);

// block.set_kind: CKBehavior::UseGraph, UseFunction.
bool use_graph(Module& m, BehaviorId b);
bool use_function(Module& m, BehaviorId b);

// block.set_kernel: CKBehavior::SetFunction, SetCallbackFunction,
// InitFctPtrFromPrototype. Only a function block has
// these; on a graph CK does nothing and so do these (false).
bool set_function(Module& m, BehaviorId block, Kernel function);
bool set_callback_function(Module& m, BehaviorId block, Kernel callback);
bool init_fct_ptr_from_prototype(Module& m, BehaviorId block, PrototypeId import, const PrototypeDesc& proto);

// block.set_meta: CKBehavior::SetType, SetAsTargetable, SetCompatibleClassID,
// SetVersion, SetPrototypeGuid.
bool set_type(Module& m, BehaviorId b, BehaviorType type);
bool set_as_targetable(Module& m, BehaviorId b, bool targetable);
bool set_compatible_class_id(Module& m, BehaviorId b, std::uint32_t cid);
bool set_version(Module& m, BehaviorId block, std::uint32_t version);
bool set_prototype_guid(Module& m, BehaviorId block, Guid guid);

// block.set_target: CKBehavior::UseTarget, ReplaceTargetParameter,
// RemoveTargetParameter. `type` is the type of the "Target" parameter UseTarget
// creates (CKParameterManager::ClassIDToGuid of the compatible class).
bool use_target(Module& m, BehaviorId b, bool use, Guid type);
ParamInId replace_target_parameter(Module& m, BehaviorId b, ParamInId target);
ParamInId remove_target_parameter(Module& m, BehaviorId b);
// UseTarget(TRUE) with the parameter already made: `b` had no target.
bool set_target_parameter(Module& m, BehaviorId b, ParamInId target);

// block.set_priority: CKBehavior::SetPriority.
bool set_priority(Module& m, BehaviorId b, std::int32_t priority);
// CKBehavior::SortSubs: the children by priority, after their entries were written one by one.
void sort_subs(Module& m, BehaviorId graph);

// block.set_flags: the program part of CKBehavior::SetFlags and ModifyFlags.
// The state bits of the word go to the state store, not here.
bool set_flags(Module& m, BehaviorId b, std::uint32_t flags);
bool modify_flags(Module& m, BehaviorId b, std::uint32_t add, std::uint32_t remove);

// set_owner: CKBehavior::SetOwner and SetSubBehaviorOwner. `object` is a
// CK_ID; 0 or an undeclared object is no owner.
bool set_owner(Module& m, BehaviorId b, std::uint32_t object);

// block.reorder: CKBehavior::MoveSubBehavior, within one priority.
bool move_sub_behavior(Module& m, BehaviorId graph, std::size_t from, std::size_t to);
// Not in CK: the children in this order, whatever their priorities. False, and nothing changes, unless `order` is what
// the graph has now, each once.
bool set_child_order(Module& m, BehaviorId graph, std::span<const BehaviorId> order);

// ---------------------------------------------------------------------- IO

// io.add: CKBehavior::CreateInput / CreateOutput (AddInput / AddOutput).
IoId create_io(Module& m, BehaviorId b, IoDirection dir, NameView name);
// The same with the IO already made.
bool add_io(Module& m, BehaviorId b, IoDirection dir, IoId io);
// io.remove: RemoveInput / RemoveOutput (detach only) and DeleteInput /
// DeleteOutput (detach and destroy).
IoId remove_io(Module& m, BehaviorId b, IoDirection dir, std::size_t pos);
bool delete_io(Module& m, BehaviorId b, IoDirection dir, std::size_t pos);
// io.replace: ReplaceInput / ReplaceOutput. An empty handle is allowed, as CK
// allows NULL. Returns the IO that was there.
IoId replace_io(Module& m, BehaviorId b, IoDirection dir, std::size_t pos, IoId io);
// io.set_type: CKBehaviorIO::SetType, and the program part of SetOldFlags
// (the direction bits; the active bit is state).
bool set_io_type(Module& m, IoId io, std::uint32_t type);
bool set_io_old_flags(Module& m, IoId io, std::uint32_t old_flags);
// set_owner: CKBehaviorIO::SetOwner.
bool set_io_owner(Module& m, IoId io, BehaviorId owner);
// io.reorder: CKBehaviorIO::MoveLink, among the links that start there.
bool move_io_link(Module& m, IoId io, std::size_t from, std::size_t to);

// -------------------------------------------------------------------- links

// link.add / link.remove: CKBehavior::AddSubBehaviorLink, RemoveSubBehaviorLink.
bool add_sub_behavior_link(Module& m, BehaviorId graph, LinkId link);
LinkId remove_sub_behavior_link(Module& m, BehaviorId graph, std::size_t pos);
LinkId remove_sub_behavior_link(Module& m, BehaviorId graph, LinkId link);
// link.set_ends: CKBehaviorLink::SetInBehaviorIO (start), SetOutBehaviorIO (end).
bool set_link_start(Module& m, LinkId link, IoId start);
bool set_link_end(Module& m, LinkId link, IoId end);
// link.set_delay: CKBehaviorLink::SetInitialActivationDelay.
bool set_link_delay(Module& m, LinkId link, std::int32_t delay);
// link.set_flags: the program part of CKBehaviorLink::SetFlags, which clears
// CK_OBJECT_BEHAVIORLINKMASK and ORs in the whole argument.
bool set_link_flags(Module& m, LinkId link, std::uint32_t flags);

// --------------------------------------------------------------- parameters

// param.add: CreateInputParameter, InsertInputParameter, AddInputParameter,
// AddOutputParameter, AddLocalParameter.
ParamInId create_input_param(Module& m, BehaviorId b, Guid type, NameView name);
ParamInId insert_input_param(Module& m, BehaviorId b, std::ptrdiff_t pos, Guid type, NameView name);
bool add_input_param(Module& m, BehaviorId b, ParamInId in);
bool add_output_param(Module& m, BehaviorId b, ParamId out);
bool add_local_param(Module& m, BehaviorId b, ParamId local);

// param.remove: RemoveInputParameter, RemoveOutputParameter, RemoveLocalParameter.
ParamInId remove_input_param(Module& m, BehaviorId b, std::size_t pos);
ParamId remove_output_param(Module& m, BehaviorId b, std::size_t pos);
ParamId remove_local_param(Module& m, BehaviorId b, std::size_t pos);

// param.replace: ReplaceInputParameter, ReplaceOutputParameter.
ParamInId replace_input_param(Module& m, BehaviorId b, std::size_t pos, ParamInId in);
ParamId replace_output_param(Module& m, BehaviorId b, std::size_t pos, ParamId out);

// param.export: ExportInputParameter, ExportOutputParameter.
bool export_input_param(Module& m, BehaviorId b, ParamInId in);
bool export_output_param(Module& m, BehaviorId b, ParamId out);
// The same for a local parameter, which CK has no function for; and at a place in the list. The owners stay: whoever
// adds a parameter sets its owner next. A place outside the list leaves the list alone, as XArray::Insert does.
bool export_local_param(Module& m, BehaviorId b, ParamId local);
bool export_input_param_at(Module& m, BehaviorId b, std::ptrdiff_t pos, ParamInId in);
bool export_output_param_at(Module& m, BehaviorId b, std::ptrdiff_t pos, ParamId out);

// param.set_type: CKParameter::SetType / SetGUID, CKParameterIn::SetType /
// SetGUID (with UpdateSource and NewName).
bool set_param_type(Module& m, ParamId p, Guid type);
bool set_param_in_type(Module& m, ParamInId in, Guid type, bool update_source,
                       std::optional<std::string_view> new_name);

// The parameters CKParameterIn::SetType with UpdateSource retypes
// (CKParameterIn.cpp SetType): `in`, then each shared input it climbs to
// while that input belongs to the previous owner's parent, and, when the last
// input reads directly from a local parameter of its owner's parent, that
// local (empty otherwise).
struct TypeWalk {
    std::vector<ParamInId> inputs;
    ParamId local;
};
TypeWalk type_walk(const Module& m, ParamInId in);

// param.set_meta: CKParameterLocal::SetAsMyselfParameter.
bool set_as_myself_parameter(Module& m, ParamId local, bool myself);

// param.set_source / param.share_source: CKParameterIn::SetDirectSource,
// ShareSourceWith.
bool set_direct_source(Module& m, ParamInId in, ParamId source);
bool share_source_with(Module& m, ParamInId in, ParamInId other);
// What it refuses: a circle of shared inputs, and a chain deeper than 1024.
bool may_share(const Module& m, ParamInId in, ParamInId other);

// param.add_dest / param.remove_dest: CKParameterOut::AddDestination,
// RemoveDestination, RemoveAllDestinations.
bool add_destination(Module& m, ParamId out, ParamId dest);
bool remove_destination(Module& m, ParamId out, ParamId dest);
bool remove_all_destinations(Module& m, ParamId out);

// set_owner: CKParameter::SetOwner (CKParameterLocal::SetOwner for a local),
// CKParameterIn::SetOwner. The owner is a behaviour or an operation.
bool set_param_owner(Module& m, ParamId p, Ref owner);
bool set_param_in_owner(Module& m, ParamInId in, Ref owner);

// --------------------------------------------------------------- operations

// op.add / op.remove: CKBehavior::AddParameterOperation, RemoveParameterOperation.
bool add_parameter_operation(Module& m, BehaviorId graph, OperationId op);
OperationId remove_parameter_operation(Module& m, BehaviorId graph, std::size_t pos);
OperationId remove_parameter_operation(Module& m, BehaviorId graph, OperationId op);

// The operation's three parameters, already made; each may be none.
bool set_operation_params(Module& m, OperationId op, ParamInId in1, ParamInId in2, ParamId out);

// set_owner: CKParameterOperation::SetOwner.
bool set_operation_owner(Module& m, OperationId op, BehaviorId owner);

// ---------------------------------------------------------------- lifecycle
//
// create: the Module::new_* constructors make floating entries as
// CKContext::CreateObject does; set_object_id records the CK_ID the world gave.

bool set_object_id(Module& m, Ref ref, std::uint32_t object_id);

// script.attach / script.detach: CKBeObject::AddScript, RemoveScript,
// RemoveAllScripts. `object` must be declared (Module::declare_object).
bool attach_script(Module& m, std::uint32_t object, BehaviorId script);
BehaviorId detach_script(Module& m, std::uint32_t object, std::size_t pos);
BehaviorId detach_script(Module& m, std::uint32_t object, BehaviorId script);

// destroy: what CKContext::DestroyObjects does to the program.
//
// dependencies() gives the entries CK destroys with `roots`: the
// closure of PrepareDependencies, in the order CK first reaches them. CK then
// processes the set in the iteration order of its CK_ID hash map, which only
// the world can reproduce; destroy() takes the set in that order.
std::vector<Ref> dependencies(const Module& m, std::span<const Ref> roots);

// Destroys `entries`, in this order: CKObjectManager::DeleteObjects marks them
// all to be deleted, then (unless CK_DESTROY_NONOTIFY, notify == false) every
// input parameter drops a source that is going and every output parameter
// drops going destinations (CheckPreDeletion), then each entry unhooks itself
// from the survivors (PreDelete), then all are freed. Survivors that still
// name a destroyed entry hold a stale handle, where CK holds a dangling
// pointer or CK_ID.
void destroy(Module& m, std::span<const Ref> entries, bool notify);

}  // namespace reck2::program
