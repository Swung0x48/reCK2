// Construction of the handle objects: CKObject, CKSceneObject, CKBehavior
// (n1-handles.md H3), CKParameterOperation (H8). What is true from construction: m_Context and m_Name;
// the context then writes the fields the program decides (the field rule at
// the head of include/reck2/ck/context.hpp). The virtual functions no step
// needs yet are in fatal_stubs.cpp.

#include <cstring>

#include "CKAll.h"

// The class ids of CKDefines.h. The headers declare these as mutable statics;
// they are constant-initialised here and never written (CK writes them at
// class registration, which reCK2 does not do).
CK_CLASSID CKObject::m_ClassID = CKCID_OBJECT;
CK_CLASSID CKSceneObject::m_ClassID = CKCID_SCENEOBJECT;
CK_CLASSID CKBehavior::m_ClassID = CKCID_BEHAVIOR;
CK_ID CKParameterOperation::m_ClassID = CKCID_PARAMETEROPERATION;  // the header declares it a CK_ID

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

// CKObject.cpp: visible, named by a copy unless the name is shared. CK takes
// m_ID from the object manager here; reCK2's context gives it the entry's
// CK_ID instead (an entry the context creates takes the next one from the
// VM's counter first: Context::create_behavior, InitFromPrototype).
CKObject::CKObject(CKContext* Context, CKSTRING name)
    : m_ID(0), m_Name(CKStrdup(name)), m_ObjectFlags(CK_OBJECT_VISIBLE), m_Context(Context) {}

CKObject::~CKObject() {
    if (!(m_ObjectFlags & CK_OBJECT_NAMESHARED)) CKDeletePointer(m_Name);
}

CK_CLASSID CKObject::GetClassID() {
    return m_ClassID;
}

CKSceneObject::CKSceneObject(CKContext* Context, CKSTRING name) : CKObject(Context, name) {}

CKSceneObject::~CKSceneObject() = default;

CK_CLASSID CKSceneObject::GetClassID() {
    return m_ClassID;
}

CKBehavior::CKBehavior(CKContext* Context, CKSTRING name)
    : CKSceneObject(Context, name),
      m_Owner(0),
      m_BehParent(0),
      m_CompatibleClassID(0),
      m_Priority(0),
      m_Flags(0),
      m_InterfaceChunk(nullptr),
      m_GraphData(nullptr),
      m_BlockData(nullptr),
      m_LastExecutionTime(0.0f),
      m_InputTargetParam(0) {}

// Nothing is allocated yet; the arrays free themselves.
CKBehavior::~CKBehavior() = default;

CK_CLASSID CKBehavior::GetClassID() {
    return m_ClassID;
}

// CKParameterOperation.cpp, the constructor without Reconstruct: no
// parameters, no owner, no function. The context writes the fields the
// program decides (the field rule).
CKParameterOperation::CKParameterOperation(CKContext* Context, CKSTRING name)
    : CKObject(Context, name),
      m_In1(nullptr),
      m_In2(nullptr),
      m_Out(nullptr),
      m_Owner(nullptr),
      m_OperationGuid(),
      m_OperationFunction(nullptr),
      m_HasOperationFunction(FALSE) {}

CKParameterOperation::~CKParameterOperation() = default;

CK_CLASSID CKParameterOperation::GetClassID() {
    return static_cast<CK_CLASSID>(m_ClassID);
}
