#pragma once

// The handle classes of parameters (n1-handles.md H5) and operations (H8). A handle is an object
// of the header class itself; these final classes add no member and no
// virtual function, only reCK2's access to the protected fields the field
// rule writes (Context::sync, context.cpp). A building block sees the header
// class and its layout.

#include <cstddef>

#include "CKAll.h"

namespace reck2::ck {

class ParamInHandle final : public CKParameterIn {
public:
    ParamInHandle(CKContext* context, CKSTRING name) : CKParameterIn(context, name, -1) {}

    CKObject*& owner() { return m_Owner; }
    CKParameterTypeDesc*& type() { return m_ParamType; }
    // The union m_OutSource / m_InShared, as the shared bit of m_ObjectFlags
    // says which member it is (CKParameterIn.h).
    CKParameter*& out_source() { return m_OutSource; }
    CKParameterIn*& in_shared() { return m_InShared; }
    const CKObject* source() const {
        return (m_ObjectFlags & CK_PARAMETERIN_SHARED) ? static_cast<const CKObject*>(m_InShared) : m_OutSource;
    }
};

// CKParameterOut or CKParameterLocal.
template <class Base>
class ParamHandle final : public Base {
public:
    ParamHandle(CKContext* context, CKSTRING name) : Base(context, name) {}

    CKObject*& owner() { return this->m_Owner; }
    CKParameterTypeDesc*& type() { return this->m_ParamType; }
};

using ParamOutHandle = ParamHandle<CKParameterOut>;
using ParamLocalHandle = ParamHandle<CKParameterLocal>;

// CKParameterOperation (H8): its three parameters and its GUID. Its owner,
// m_Owner, has public inline accessors in the header.
class OperationHandle final : public CKParameterOperation {
public:
    OperationHandle(CKContext* context, CKSTRING name) : CKParameterOperation(context, name) {}

    CKParameterIn*& in1() { return m_In1; }
    CKParameterIn*& in2() { return m_In2; }
    CKParameterOut*& out() { return m_Out; }
    CKGUID& guid() { return m_OperationGuid; }
};

// The handle of a world object (graph-bytecode.md 8.6; Context::world_object):
// a CKBeObject with no entry, one per CK_ID for its whole life. Its class is
// its object row's (GetClassID reads the row, so the handle keeps no copy),
// CKCID_BEOBJECT without a row (a trace without world records: round two's
// H9 owner). Its own state is the messages it received last frame, which
// whoever drives the VM gives it (CKMessageManager delivers them in CK:
// RemoveAllLastFrameMessage, then AddLastFrameMessage per message), and the
// waiting count of SetAsWaitingForMessages. m_Name points at the row's name
// (the field rule, Context::sync), which the handle does not own.
class WorldObjectHandle final : public CKBeObject {
public:
    WorldObjectHandle(CKContext* context, CK_ID id) : CKBeObject(context, nullptr) { m_ID = id; }
    ~WorldObjectHandle() override { m_Name = nullptr; }  // the row's, not ours to free

    CK_CLASSID GetClassID() override;  // context.cpp

    // The message types of last frame, in their order, each a new message.
    void set_last_frame_messages(const CKMessageType* types, std::size_t count) {
        RemoveAllLastFrameMessage();
        for (std::size_t i = 0; i < count; ++i) {
            CKMessage* msg = new CKMessage(m_Context);
            msg->SetMsgType(types[i]);
            AddLastFrameMessage(msg);
            msg->Release();
        }
    }
};

// Ends the process after reporting `what` (fatal_stubs.cpp, the one place of
// the library that may): a CK call reCK2 cannot answer as CK would, where
// any answer would differ silently.
[[noreturn]] void fatal(const char* what);

}  // namespace reck2::ck
