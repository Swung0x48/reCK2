#pragma once

// Edits with their state rules (docs/spec/graph-bytecode.md sections 6 and
// 8.1; n1-handles.md H2). Each function is one CK method: the program edit of
// edit.hpp, then what the same method does to the state of entries that
// already exist, following Ballanced's CK2 (the comment of each function
// names the source). The entries an edit creates or frees get or lose their
// state at the next Store::sync, which the caller runs after every edit.
//
// Only these edits carry their state part so far. Others leave the state as
// it was where CK changes it (found by every edit.cpp call that changes a
// parameter's type or a behaviour's or local's owner):
// - AddSubBehavior, AddLocalParameter, AddScript, RemoveScript,
//   SetSubBehaviorOwner and Copy reach CKParameterLocal::SetOwner without
//   rewriting "myself" locals here;
// - CKBehavior::UseFunction deletes the graph data (delayed list, iterator
//   stack);
// - Copy copies state: CKBehaviorLink::Copy the countdown and the old flags
//   without IN_DELAYED_LIST; CKParameter::Copy the value; CKBehavior::Copy
//   the behaviour flags without RESERVED0 and EXECUTEDLASTFRAME (so ACTIVE
//   and WAITSFORMESSAGE go along) and the whole BehaviorGraphData (delayed
//   list, iterator stack and its index); CKBehaviorIO::Copy CK_OBJECT_IOMASK
//   (the active bit); CKParameter::Copy and CKParameterIn::Copy
//   CK_OBJECT_PARAMMASK (the disabled bit and, on a parameter,
//   delete-after-use).
// And one difference: a "myself" type the registry does not know. CK's
// SetType then returns and keeps the old type; the program edit takes the
// new one (edit.cpp myself_type). The value is the same either way: not
// reset, then the CK_ID written. In CK the type comes from ClassIDToType,
// which only gives registered types, or is CKPGUID_BEOBJECT.
//
// A destroyed link that sits in a graph's delayed list stays there as a stale
// handle: CKBehaviorLink::PreDelete takes it out of its start IO's list and
// of the link list of that IO's owner, not out of m_Links, which keeps a
// dangling pointer (CKBehaviorLink.cpp). The scheduler drops the stale handle
// at that graph's next CheckBehaviorActivity and does nothing else with it.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "reck2/program/ids.hpp"
#include "reck2/program/program.hpp"
#include "reck2/state/store.hpp"
#include "reck2/value/types.hpp"

namespace reck2::state {

// CKBehavior::AddSubBehaviorLink: on success the link's
// CKBL_OLD_IN_DELAYED_LIST is cleared, also when the graph lists it already.
bool add_sub_behavior_link(program::Module& m, Store& s, program::BehaviorId graph, program::LinkId link);

// CKBehavior::RemoveSubBehaviorLink(int) and (CKBehaviorLink*): the link
// leaves the graph's links and the first place it has in the graph's delayed
// list; it keeps CKBL_OLD_IN_DELAYED_LIST, which AddSubBehaviorLink clears
// when it comes back.
program::LinkId remove_sub_behavior_link(program::Module& m, Store& s, program::BehaviorId graph, std::size_t pos);
program::LinkId remove_sub_behavior_link(program::Module& m, Store& s, program::BehaviorId graph,
                                         program::LinkId link);

// CKParameter::SetType and SetGUID: the value stays or becomes the new type's
// initial value as value::TypeRegistry::retype decides; an unregistered type
// or the same type changes nothing, the program included. False only for an
// invalid handle.
bool set_param_type(program::Module& m, Store& s, const value::TypeRegistry& types, program::ParamId p,
                    program::Guid type);

// CKParameterIn::SetType and SetGUID: the program edit; with UpdateSource the
// local parameter the walk ends at (program::type_walk) takes the type as
// CKParameter::SetType does (set_param_type: the value stays or resets, an
// unregistered type changes nothing).
bool set_param_in_type(program::Module& m, Store& s, const value::TypeRegistry& types, program::ParamInId in,
                       program::Guid type, bool update_source, std::optional<std::string_view> new_name);

// CKParameterLocal::SetAsMyselfParameter: TRUE gives the local its owner's
// object type (SetType, so the value may reset) and then its owner's CK_ID
// (Store::write_myself); FALSE only clears the flag.
bool set_as_myself_parameter(program::Module& m, Store& s, const value::TypeRegistry& types,
                             program::ParamId local, bool myself);

// CKParameter::SetOwner, and CKParameterLocal::SetOwner, which calls
// SetAsMyselfParameter(TRUE) on a "myself" local every time, also for the
// same owner.
bool set_param_owner(program::Module& m, Store& s, const value::TypeRegistry& types, program::ParamId p,
                     program::Ref owner);

// CKBehavior::SetOwner (without the callbacks): every behaviour of the
// subtree whose owner object changes calls SetOwner(this) on its locals, so
// its "myself" locals take the new object's type and CK_ID.
bool set_owner(program::Module& m, Store& s, const value::TypeRegistry& types, program::BehaviorId b,
               std::uint32_t object);

}  // namespace reck2::state
