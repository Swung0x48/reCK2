#pragma once

// The CK flag words. The two that mix program bits and state bits are split
// into a program mask and a state mask.
//
// Values are from Ballanced's CK2 include/CKEnums.h (CK_BEHAVIOR_FLAGS,
// CK_OBJECT_FLAGS). A bit is "state" when CK writes it while scripts run;
// every other bit, named or not, is "program": it changes only through edits,
// loading, copying or prototype binding. One exception: the link bit
// ACTIVATEDLASTFRAME has no writer and is state by its CKEnums.h description.
// For each word the two masks are disjoint and cover all 32 bits, so CK's
// whole-word GetFlags / SetFlags / ModifyFlags split into the two parts and
// join back without loss. Evidence per bit: the flag-word table at the
// end of section 2 of docs/spec/graph-bytecode.md.

#include <array>
#include <cstddef>
#include <cstdint>

#include "reck2/program/ids.hpp"

namespace reck2::program {

// CKBehavior::m_Flags (CK_BEHAVIOR_FLAGS).
namespace behavior_flags {
inline constexpr std::uint32_t Active = 0x00000001;
inline constexpr std::uint32_t Script = 0x00000002;
inline constexpr std::uint32_t Priority = 0x00000004;
inline constexpr std::uint32_t UseFunction = 0x00000008;
inline constexpr std::uint32_t CompatibleClassId = 0x00000010;
inline constexpr std::uint32_t CustomSettingsEditDialog = 0x00000020;
inline constexpr std::uint32_t WaitsForMessage = 0x00000040;
inline constexpr std::uint32_t VariableInputs = 0x00000080;
inline constexpr std::uint32_t VariableOutputs = 0x00000100;
inline constexpr std::uint32_t VariableParameterInputs = 0x00000200;
inline constexpr std::uint32_t VariableParameterOutputs = 0x00000400;
// A script that stays active and is not run, because the host does not need it: no name in CKEnums.h,
// CKBEHAVIOR_SKIPPED in the engine's patches (sdk/patches/0112).
inline constexpr std::uint32_t Skipped = 0x00000800;
inline constexpr std::uint32_t Topmost = 0x00004000;
inline constexpr std::uint32_t BuildingBlock = 0x00008000;
inline constexpr std::uint32_t MessageSender = 0x00010000;
inline constexpr std::uint32_t MessageReceiver = 0x00020000;
inline constexpr std::uint32_t Targetable = 0x00040000;
inline constexpr std::uint32_t CustomEditDialog = 0x00080000;
inline constexpr std::uint32_t Reserved0 = 0x00100000;  // queued in the graph's iterator stack
inline constexpr std::uint32_t ExecutedLastFrame = 0x00200000;
inline constexpr std::uint32_t DeactivateNextFrame = 0x00400000;
inline constexpr std::uint32_t ResetNextFrame = 0x00800000;
inline constexpr std::uint32_t InternallyCreatedInputs = 0x01000000;
inline constexpr std::uint32_t InternallyCreatedOutputs = 0x02000000;
inline constexpr std::uint32_t InternallyCreatedInputParams = 0x04000000;
inline constexpr std::uint32_t InternallyCreatedOutputParams = 0x08000000;
inline constexpr std::uint32_t ActivateNextFrame = 0x10000000;
inline constexpr std::uint32_t Locked = 0x20000000;
inline constexpr std::uint32_t InternallyCreatedLocalParams = 0x40000000;
inline constexpr std::uint32_t LaunchedOnce = 0x80000000;

// Bits written at run time. LAUNCHEDONCE: set by CKBehavior::Reset, cleared by
// Load and dropped by Save, read only by Activate, which resets a behaviour
// whose whole word is 0. LOCKED is not here: only
// InitFctPtrFromPrototype (prototype binding) sets it, and Save leaves it out of
// the saved word for non-building-blocks (CKBehavior::Save).
inline constexpr std::uint32_t StateMask = Active | WaitsForMessage | Reserved0 | ExecutedLastFrame |
                                           DeactivateNextFrame | ResetNextFrame | ActivateNextFrame |
                                           LaunchedOnce | Skipped;
inline constexpr std::uint32_t ProgramMask = ~StateMask;
}  // namespace behavior_flags

// CKBehaviorLink::m_OldFlags (CKBehaviorLink.h): the scheduler's own word, all
// of it state.
namespace link_old_flags {
inline constexpr std::uint32_t InDelayedList = 0x00000001;
inline constexpr std::uint32_t TriggeredThisFrame = 0x00000002;
}  // namespace link_old_flags

// CKObject::m_ObjectFlags (CK_OBJECT_FLAGS). The high bits mean different
// things on different classes (0x10000000 is CK_BEHAVIORIO_IN on an IO and
// CKBEHAVIORLINK_RESERVED on a link), so the masks are per entry kind.
namespace object_flags {
// Generic CKObject bits the edit operations touch.
inline constexpr std::uint32_t Visible = 0x00000040;  // every new CKObject (CKObject::CKObject)
inline constexpr std::uint32_t NameShared = 0x00000080;
inline constexpr std::uint32_t HierarchicalHide = 0x00000200;
inline constexpr std::uint32_t Dynamic = 0x00000108;  // CK_OBJECT_DYNAMIC, includes CK_OBJECT_FREEID
inline constexpr std::uint32_t ParamMask = 0x0FC00000;  // CK_OBJECT_PARAMMASK
inline constexpr std::uint32_t IoMask = 0xF0000000;     // CK_OBJECT_IOMASK

inline constexpr std::uint32_t ParamOutSettings = 0x00400000;
inline constexpr std::uint32_t ParamOutParamOp = 0x00800000;
inline constexpr std::uint32_t ParamDisabled = 0x01000000;
inline constexpr std::uint32_t ParamThis = 0x02000000;
inline constexpr std::uint32_t ParamInShared = 0x04000000;
inline constexpr std::uint32_t ParamOutDeleteAfterUse = 0x08000000;

inline constexpr std::uint32_t IoIn = 0x10000000;
inline constexpr std::uint32_t IoOut = 0x20000000;
inline constexpr std::uint32_t IoActive = 0x40000000;
inline constexpr std::uint32_t IoTypeMask = IoIn | IoOut;

inline constexpr std::uint32_t LinkReserved = 0x10000000;
inline constexpr std::uint32_t LinkActivatedLastFrame = 0x20000000;

// State bits of the object flag word, per entry kind:
// - IO: the active bit (CKBehaviorIO::Activate).
// - input, output and local parameters: DISABLED. Building blocks write it on
//   inputs (CKParameterIn::Enable, directly or through
//   CKBehavior::EnableInputParameter) and on outputs (CKParameter::Enable through
//   CKBehavior::EnableOutputParameter). No writer on locals was found; the same
//   bit is classified the same way there.
// - output and local parameters also: DELETEAFTERUSE. CKMessage::AddParameter
//   sets or clears it through CKParameter::MessageDeleteAfterUse on every call,
//   and building blocks call it at run time with a graph parameter
//   (SendMes.cpp, BroadcastMessage.cpp, SendMessageToGroup.cpp); the message
//   destructor reads it. CKParameter::Load and CKParameterOut::Load clear it. An
//   input parameter is not a CKParameter, so the bit is not state there.
// - link: ACTIVATEDLASTFRAME. Neither CK2 nor the building blocks write it; it is
//   state by its CKEnums.h description. The link's scheduler bits are in a
//   separate word (CKBehaviorLink::m_OldFlags), which is all state.
// - behaviour, operation: none. A prototype import is not a CKObject.
inline constexpr std::array<std::uint32_t, KindCount> StateMaskByKind = {
    0,                                       // Kind::Behavior
    IoActive,                                // Kind::Io
    LinkActivatedLastFrame,                  // Kind::Link
    ParamDisabled,                           // Kind::ParamIn
    ParamDisabled | ParamOutDeleteAfterUse,  // Kind::Param
    0,                                       // Kind::Operation
    0,                                       // Kind::Prototype
};

constexpr std::uint32_t state_mask(Kind kind) {
    return StateMaskByKind[static_cast<std::size_t>(kind)];
}

constexpr std::uint32_t program_mask(Kind kind) {
    return ~state_mask(kind);
}
}  // namespace object_flags

}  // namespace reck2::program
