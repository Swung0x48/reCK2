// CKObject and the world classes above and beside the script classes: CKSceneObject, CKBeObject, CKMessage. The virtual
// functions no step needs yet are in fatal_stubs.cpp.

#include <cstdint>
#include <cstring>
#include <utility>

#include "CKAll.h"
#include "../classes/access.hpp"
#include "handles.hpp"
#include "reck2/ck/context.hpp"

// The class ids of CKDefines.h. The headers declare these as mutable statics;
// they are constant-initialised here and never written (CK writes them at
// class registration, which reCK2 does not do).
CK_CLASSID CKObject::m_ClassID = CKCID_OBJECT;
CK_CLASSID CKSceneObject::m_ClassID = CKCID_SCENEOBJECT;
CK_CLASSID CKBeObject::m_ClassID = CKCID_BEOBJECT;

// CKGlobals.cpp CKStrdup / CKDeletePointer: a NULL string stays NULL, and
// what CKStrdup allocates is freed as a byte array.
char* CKStrdup(CKSTRING string) {
    if (!string) return nullptr;
    const std::size_t size = std::strlen(string) + 1;
    char* copy = new char[size];
    std::memcpy(copy, string, size);
    return copy;
}

void CKDeletePointer(void* ptr) {
    delete[] static_cast<CKBYTE*>(ptr);
}

// CKGlobals.cpp CKStrupr: ASCII letters only, in place, whatever the locale.
char* CKStrupr(char* string) {
    if (!string) return nullptr;
    for (char* c = string; *c; ++c)
        if (*c >= 'a' && *c <= 'z') *c = static_cast<char>(*c - ('a' - 'A'));
    return string;
}

// CKGlobals.cpp CKIsChildClassOf(CKObject*, CK_CLASSID): FALSE for NULL, for
// class 0 and for a class past the class table (CK checks that before "every
// class is its own child"), and for a negative class (CK's is undefined: it
// reads its bit table at that index); else the object's class (GetClassID:
// a world object's is its row's) against the table, here the VM's
// (program::ClassHierarchy::is_child_of). CK's table also holds the classes
// plug-ins register; the VM's has only those its module was given.
CKBOOL CKIsChildClassOf(CKObject* obj, CK_CLASSID parent) {
    if (!obj || parent <= 0)
        return FALSE;
    const reck2::program::ClassHierarchy& classes =
        reck2::ck::context_of(*obj->GetCKContext()).vm().module.classes();
    const auto cid = static_cast<std::uint32_t>(parent);
    if (cid >= classes.end())
        return FALSE;
    return classes.is_child_of(static_cast<std::uint32_t>(obj->GetClassID()), cid) ? TRUE : FALSE;
}

CKBOOL CKIsChildClassOf(CK_CLASSID child, CK_CLASSID parent) {
    static const reck2::program::ClassHierarchy classes;
    return classes.is_child_of(static_cast<std::uint32_t>(child), static_cast<std::uint32_t>(parent));
}

// CKObject.cpp: visible, named by a copy, with a CK_ID of the context.
CKObject::CKObject(CKContext* Context, CKSTRING name)
    : m_ID(Context ? reck2::ck::context_of(*Context).take_id() : 0),
      m_Name(CKStrdup(name)),
      m_ObjectFlags(CK_OBJECT_VISIBLE),
      m_Context(Context) {}

CKObject::~CKObject() {
    if (!(m_ObjectFlags & CK_OBJECT_NAMESHARED)) CKDeletePointer(m_Name);
}

CK_CLASSID CKObject::GetClassID() {
    return m_ClassID;
}

// CKObject.cpp SetName. Here an object always owns a copy, and the module has the name too, with the shared bit, for
// whoever compares it with a trace. A world object is not renamed (graph-bytecode.md 8.6): fatal.
void CKObject::SetName(CKSTRING Name, CKBOOL shared) {
    if (Name == m_Name)
        return;
    const reck2::program::Ref entry = reck2::own::Access::entry(this);
    if (!entry)
        reck2::ck::fatal("CKObject::SetName on a world object");
    CKDeletePointer(std::exchange(m_Name, CKStrdup(Name)));
    reck2::program::set_name(reck2::ck::context_of(*m_Context).vm().module, entry, reck2::own::view(m_Name),
                             shared != FALSE);
}

CKSceneObject::CKSceneObject(CKContext* Context, CKSTRING name) : CKObject(Context, name) {}

CKSceneObject::~CKSceneObject() = default;

CK_CLASSID CKSceneObject::GetClassID() {
    return m_ClassID;
}

// CKBeObject.cpp: no scripts, no messages, not waiting for any.
CKBeObject::CKBeObject(CKContext* Context, CKSTRING name)
    : CKSceneObject(Context, name),
      m_ScriptArray(nullptr),
      m_LastFrameMessages(nullptr),
      m_Waiting(0),
      m_Priority(0),
      m_LastExecutionTime(0.0f) {}

// CKBeObject.cpp's default constructor takes its context from a process-wide
// table (::GetCKContext(0)); reCK2 has none, so the object starts without
// one, as CKObject(nullptr, nullptr) does. Its only user is a world handle of
// an interface class (CK3dEntity has no other constructor), which sets its
// context and CK_ID itself (WorldHandle, handles.hpp).
CKBeObject::CKBeObject() : CKBeObject(nullptr, nullptr) {}

CKBeObject::~CKBeObject() {
    RemoveAllLastFrameMessage();
    delete m_LastFrameMessages;
}

CK_CLASSID CKBeObject::GetClassID() {
    return m_ClassID;
}

// CKBeObject.cpp: the messages CKMessageManager delivered to the object last
// frame, each held by one reference; whether it waits for messages is a
// count of SetAsWaitingForMessages(TRUE) less those of FALSE, never below 0.
int CKBeObject::GetLastFrameMessageCount() {
    return m_LastFrameMessages ? m_LastFrameMessages->Size() : 0;
}

CKMessage* CKBeObject::GetLastFrameMessage(int pos) {
    if (m_LastFrameMessages && pos >= 0 && pos < m_LastFrameMessages->Size())
        return (*m_LastFrameMessages)[pos];
    return nullptr;
}

void CKBeObject::SetAsWaitingForMessages(CKBOOL wait) {
    if (wait)
        ++m_Waiting;
    else if (--m_Waiting < 0)
        m_Waiting = 0;
}

CKERROR CKBeObject::AddLastFrameMessage(CKMessage* msg) {
    if (!msg)
        return CKERR_INVALIDPARAMETER;
    if (!m_LastFrameMessages)
        m_LastFrameMessages = new XArray<CKMessage*>();
    if (!m_LastFrameMessages->IsHere(msg)) {
        m_LastFrameMessages->PushBack(msg);
        msg->AddRef();
    }
    m_Context->GetBehaviorManager()->MessageCame(this);
    return CK_OK;
}

CKERROR CKBeObject::RemoveAllLastFrameMessage() {
    if (m_LastFrameMessages) {
        for (XArray<CKMessage*>::Iterator it = m_LastFrameMessages->Begin(); it != m_LastFrameMessages->End(); ++it)
            if (*it)
                (*it)->Release();
        m_LastFrameMessages->Resize(0);
    }
    return CK_OK;
}

// The script list of an object is the context's (Context::set_scripts), by CK_ID: a script that is gone is no script here,
// where CK's list would have dropped it.
int CKBeObject::GetScriptCount() {
    return static_cast<int>(reck2::ck::context_of(*m_Context).scripts(m_ID).size());
}

CKBehavior* CKBeObject::GetScript(int pos) {
    reck2::ck::Context& context = reck2::ck::context_of(*m_Context);
    CKObject* const script = context.script_object(reck2::own::at(context.scripts(m_ID), pos));
    return script && script->GetClassID() == CKCID_BEHAVIOR ? static_cast<CKBehavior*>(script) : nullptr;
}

// CKBeObject.cpp, without what follows a new priority there: a sort of the active objects when the object is in the
// current scene. There is no scene here.
int CKBeObject::GetPriority() {
    return m_Priority;
}

void CKBeObject::SetPriority(int priority) {
    m_Priority = priority;
}

int CKBeObject::BeObjectPrioritySort(const void* o1, const void* o2) {
    CKBeObject* const a = *static_cast<CKBeObject* const*>(o1);
    CKBeObject* const b = *static_cast<CKBeObject* const*>(o2);
    return a && b ? b->GetPriority() - a->GetPriority() : 0;
}

// CKBeObject.cpp and, for the marks of what ran last frame that the reference interpreter keeps, CKBehavior.cpp.
void CKBeObject::ResetExecutionTime() {
    m_LastExecutionTime = 0.0f;
    for (int i = 0; i < GetScriptCount(); ++i)
        if (CKBehavior* const script = GetScript(i)) {
            script->ResetExecutionTime();
            reck2::ck::context_of(*m_Context).vm().interp.reset_execution_time(reck2::own::Access::id(script));
        }
}

// CKMessage.cpp: a message of no type, sent to a single object, with one
// reference, freed by its last Release. No parameters are ever attached here.
CKMessage::CKMessage(CKContext* context)
    : m_RefCount(1),
      m_MessageType(-1),
      m_Parameters(nullptr),
      m_SendingType(CK_MESSAGE_SINGLE),
      m_Sender(0),
      m_BroadcastCid(0),
      m_Context(context) {}

CKMessage::~CKMessage() = default;

int CKMessage::AddRef() {
    return ++m_RefCount;
}

int CKMessage::Release() {
    if (--m_RefCount <= 0) {
        delete this;
        return 0;
    }
    return m_RefCount;
}
