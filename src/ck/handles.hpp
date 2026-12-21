#pragma once

// The handle classes of parameters (n1-handles.md H5) and operations (H8). A handle is an object
// of the header class itself; these final classes add no member and no
// virtual function, only reCK2's access to the protected fields the field
// rule writes (Context::sync, context.cpp). A building block sees the header
// class and its layout. The world handles (graph-bytecode.md 8.6) follow.

#include <cstddef>
#include <type_traits>

#include "CKAll.h"
#include "reck2/state/world.hpp"

namespace reck2::ck {

// The class of a world object: its object row's; CKCID_BEOBJECT without one
// (an H9 owner). context.cpp.
CK_CLASSID world_class_id(CKContext& context, CK_ID id);

// The world area of a context, and the end of a member that needs a record
// of `family` (entity, group, array) of `id` the world area does not have
// (context.cpp).
state::World& world_of(CKContext* context);
[[noreturn]] void no_record(CK_ID id, const char* family);

// The field rule on a world handle with a row (context.cpp): m_Name is the
// row's own string, m_ObjectFlags its display bits (the inline IsVisible and
// IsHierarchicallyHide read them). m_ID is the handle's from the start.
void write_world_fields(CKObject& h, const state::ObjectRow& row);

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

// What every world handle is (graph-bytecode.md 8.6; Context::world_object):
// an object of a header class `Base` with no entry, one per CK_ID for its
// whole life. Its class is its object row's (GetClassID reads the row, so the
// handle keeps no copy), CKCID_BEOBJECT without a row (a trace without world
// records: round two's H9 owner). Its own state is the messages it received
// last frame, which whoever drives the VM gives it (CKMessageManager delivers
// them in CK: RemoveAllLastFrameMessage, then AddLastFrameMessage per
// message), and the waiting count of SetAsWaitingForMessages. m_Name points at
// the row's name (the field rule, write_world_fields), which the handle does
// not own.
//
// Base is built by its constructor from a context and a name (NULL: m_Name
// is the row's), or by its default constructor where it has no other:
// CK3dEntity, an interface, reaches CKBeObject() (objects.cpp). The handle
// then takes its context and CK_ID.
template <class Base>
class WorldHandle : public Base {
public:
    WorldHandle(CKContext* context, CK_ID id)
        requires std::is_constructible_v<Base, CKContext*, CKSTRING>
        : Base(context, nullptr) {
        this->m_ID = id;
    }
    WorldHandle(CKContext* context, CK_ID id) {
        this->m_ID = id;
        this->m_Context = context;
    }
    ~WorldHandle() override { this->m_Name = nullptr; }  // the row's, not ours to free

    CK_CLASSID GetClassID() override { return world_class_id(*this->m_Context, this->m_ID); }

    // The message types of last frame, in their order, each a new message.
    void set_last_frame_messages(const CKMessageType* types, std::size_t count) {
        this->RemoveAllLastFrameMessage();
        for (std::size_t i = 0; i < count; ++i) {
            CKMessage* msg = new CKMessage(this->m_Context);
            msg->SetMsgType(types[i]);
            this->AddLastFrameMessage(msg);
            msg->Release();
        }
    }
};

// A world object of a class below CKBeObject and outside CKRenderObject.
class WorldObjectHandle final : public WorldHandle<CKBeObject> {
public:
    using WorldHandle::WorldHandle;
};

// A group (CKCID_GROUP) and a data array (CKCID_DATAARRAY): the header
// classes' exported members, which reCK2 defines on CKGroup and CKDataArray
// themselves (group.cpp, array.cpp), read and write the world area's group
// and array records; the header's fields (m_ObjectArray, m_DataMatrix, ...)
// stay empty, and no listed block reads them.
class GroupHandle final : public WorldHandle<CKGroup> {
public:
    using WorldHandle::WorldHandle;
};

class ArrayHandle final : public WorldHandle<CKDataArray> {
public:
    using WorldHandle::WorldHandle;
};

// A 3D entity (CKCID_3DENTITY, CKCID_3DOBJECT; entity.cpp, graph-bytecode.md
// 8.6): its transform is the world area's entity record, which the members
// read and write. CK3dEntity is an interface of pure virtual functions; the
// header declares them once more without "= 0" for a class that implements
// them (CK_3DIMPLEMENTATION, as the render engine's RCK3dEntity does), so
// every one is declared here in the header's own words. The members the
// listed blocks need are in entity.cpp; every other one, and CKRenderObject's,
// is fatal (fatal_stubs.cpp). CK3dObject adds no virtual function, so one
// class serves both; the classes below CK3dEntity that do add some (cameras,
// lights, characters, ...) have no handle class yet.
class EntityHandle final : public WorldHandle<CK3dEntity> {
public:
    using WorldHandle::WorldHandle;

#undef CK_PURE
#define CK_3DIMPLEMENTATION
#include "CK3dEntity.h"
#undef CK_3DIMPLEMENTATION
#undef CK_PURE
#define CK_PURE = 0  // what the first inclusion defined it as

    // CKRenderObject
    CKBOOL IsInRenderContext(CKRenderContext* context) override;
    CKBOOL IsRootObject() override;
    CKBOOL IsToBeRendered() override;
    void SetZOrder(int Z) override;
    int GetZOrder() override;
    CKBOOL IsToBeRenderedLast() override;
    CKBOOL AddPreRenderCallBack(CK_RENDEROBJECT_CALLBACK Function, void* Argument, CKBOOL Temp) override;
    CKBOOL RemovePreRenderCallBack(CK_RENDEROBJECT_CALLBACK Function, void* Argument) override;
    CKBOOL SetRenderCallBack(CK_RENDEROBJECT_CALLBACK Function, void* Argument) override;
    CKBOOL RemoveRenderCallBack() override;
    CKBOOL AddPostRenderCallBack(CK_RENDEROBJECT_CALLBACK Function, void* Argument, CKBOOL Temp) override;
    CKBOOL RemovePostRenderCallBack(CK_RENDEROBJECT_CALLBACK Function, void* Argument) override;
    void RemoveAllCallbacks() override;

    // CKObject
    void Show(CK_OBJECT_SHOWOPTION show) override;
    CKBOOL IsVisible() override;
};

// Ends the process after reporting `what` (fatal_stubs.cpp, the one place of
// the library that may): a CK call reCK2 cannot answer as CK would, where
// any answer would differ silently.
[[noreturn]] void fatal(const char* what);

// atoi in the C locale (types.cpp): the number at the start of `text` after
// white space, 0 when there is none; fatal out of range.
int read_int(const char* text);

}  // namespace reck2::ck
