// What a building block's source calls to describe itself: CKObjectDeclaration
// (its FillBehavior...Decl function) and CKBehaviorPrototype (its creation
// function). Behaviour from CKObjectDeclaration.cpp, CKBehaviorPrototype.cpp
// and CKGlobals.cpp. Only the members a compiled block or the declaration
// step (blocks.cpp) calls are here, and every slot of the prototype's vtable.

#include <algorithm>
#include <cstddef>
#include <cstring>

#include "CKAll.h"

// ---- CKObjectDeclaration

CKObjectDeclaration* CreateCKObjectDeclaration(CKSTRING Name) {
    return new CKObjectDeclaration(Name);
}

// CKObjectDeclaration.cpp: version -1, a prototype declaration that applies to
// any object until the block says otherwise.
CKObjectDeclaration::CKObjectDeclaration(CKSTRING Name)
    : m_Guid(),
      m_CompatibleClassID(CKCID_OBJECT),
      m_CreationFunction(nullptr),
      m_Version(0xFFFFFFFFu),
      m_Description(nullptr),
      m_Proto(nullptr),
      m_Type(CKDLL_BEHAVIORPROTOTYPE),
      m_AuthorGuid(),
      m_AuthorName(nullptr),
      m_Category(nullptr),
      m_Name(Name),
      m_PluginIndex(-1) {}

CKObjectDeclaration::~CKObjectDeclaration() {
    delete[] m_Description;
    delete[] m_AuthorName;
    delete[] m_Category;
}

void CKObjectDeclaration::SetDescription(CKSTRING Description) {
    delete[] m_Description;
    m_Description = CKStrdup(Description);
}

void CKObjectDeclaration::SetGuid(CKGUID guid) { m_Guid = guid; }
CKGUID CKObjectDeclaration::GetGuid() { return m_Guid; }
void CKObjectDeclaration::SetType(int type) { m_Type = type; }
void CKObjectDeclaration::SetCreationFunction(CKDLL_CREATEPROTOFUNCTION f) { m_CreationFunction = f; }
CKDLL_CREATEPROTOFUNCTION CKObjectDeclaration::GetCreationFunction() { return m_CreationFunction; }
void CKObjectDeclaration::SetAuthorGuid(CKGUID guid) { m_AuthorGuid = guid; }

void CKObjectDeclaration::SetAuthorName(CKSTRING Name) {
    delete[] m_AuthorName;
    m_AuthorName = CKStrdup(Name);
}

void CKObjectDeclaration::SetVersion(CKDWORD verion) { m_Version = verion; }
CKDWORD CKObjectDeclaration::GetVersion() { return m_Version; }
void CKObjectDeclaration::SetCompatibleClassId(CK_CLASSID id) { m_CompatibleClassID = id; }
CK_CLASSID CKObjectDeclaration::GetCompatibleClassId() { return m_CompatibleClassID; }

void CKObjectDeclaration::SetCategory(CKSTRING cat) {
    delete[] m_Category;
    m_Category = CKStrdup(cat);
}

// ---- The two description records of a prototype

CKPARAMETER_DESC::CKPARAMETER_DESC()
    : Name(nullptr), Guid(), Type(0), DefaultValueString(nullptr), DefaultValue(nullptr), DefaultValueSize(0),
      Owner(-1) {}

CKPARAMETER_DESC::~CKPARAMETER_DESC() {
    CKDeletePointer(Name);
    CKDeletePointer(DefaultValueString);
    delete[] DefaultValue;
}

CKBEHAVIORIO_DESC::CKBEHAVIORIO_DESC() : Name(nullptr), Flags(0) {}

CKBEHAVIORIO_DESC::~CKBEHAVIORIO_DESC() {
    CKDeletePointer(Name);
}

// ---- CKBehaviorPrototype

namespace {

// CKPARAMETER_DESC::Type, as CKBehaviorPrototype.cpp writes it.
enum ParameterKind : int { Local = 0, In = 1, Out = 2, Setting = 3 };

// CK keeps each list of a prototype as a counted array of pointers that grows
// by one at every declaration; a block reads it back through the inline
// getters (GetInIOList ...). Returns the new item's position.
template <class T>
int append(T**& list, int& count, T* item) {
    T** grown = new T*[static_cast<std::size_t>(count) + 1];
    if (list) {
        std::copy(list, list + count, grown);
        delete[] list;
    }
    grown[count] = item;
    list = grown;
    return count++;
}

CKBEHAVIORIO_DESC* io(CKSTRING name, CKDWORD flags) {
    auto* d = new CKBEHAVIORIO_DESC();
    d->Name = CKStrdup(name);
    d->Flags = flags;
    return d;
}

// A parameter whose default value is given as text (kept as text).
CKPARAMETER_DESC* parameter(CKSTRING name, CKGUID type, int kind, CKSTRING text) {
    auto* d = new CKPARAMETER_DESC();
    d->Name = CKStrdup(name);
    d->Guid = type;
    d->Type = kind;
    d->DefaultValueString = CKStrdup(text);
    return d;
}

// A parameter whose default value is given as bytes; none if size <= 0.
CKPARAMETER_DESC* parameter(CKSTRING name, CKGUID type, int kind, const void* value, int size) {
    CKPARAMETER_DESC* d = parameter(name, type, kind, nullptr);
    if (value && size > 0) {
        d->DefaultValue = new CKBYTE[static_cast<std::size_t>(size)];
        d->DefaultValueSize = size;
        std::memcpy(d->DefaultValue, value, static_cast<std::size_t>(size));
    }
    return d;
}

template <class T>
void free_list(T** list, int count) {
    for (int i = 0; i < count; ++i) delete list[i];
    delete[] list;
}

}  // namespace

CKBehaviorPrototype* CreateCKBehaviorPrototype(CKSTRING Name) {
    return new CKBehaviorPrototype(Name);
}

// CKBehaviorPrototype.cpp: a normal prototype for no particular class, every
// callback message wanted, nothing declared.
CKBehaviorPrototype::CKBehaviorPrototype(CKSTRING Name)
    : m_Guid(),
      m_bFlags(CK_BEHAVIORPROTOTYPE_NORMAL),
      m_BehaviorFlags(CKBEHAVIOR_NONE),
      m_ApplyTo(0),
      m_FctPtr(nullptr),
      m_CallbackFctPtr(nullptr),
      m_CallBackMask(static_cast<CKDWORD>(CKCB_BEHAVIORALL)),
      m_InIOCount(0),
      m_OutIOCount(0),
      m_InParameterCount(0),
      m_LocalParameterCount(0),
      m_OutParameterCount(0),
      m_InIOList(nullptr),
      m_OutIOList(nullptr),
      m_InParameterList(nullptr),
      m_OutParameterList(nullptr),
      m_LocalParameterList(nullptr),
      m_BehaviorType(CKBEHAVIORTYPE_BASE),
      m_CallBackParam(nullptr),
      m_SourceObjectDeclaration(nullptr),
      m_Name(Name ? Name : "") {}

CKBehaviorPrototype::~CKBehaviorPrototype() {
    free_list(m_InIOList, m_InIOCount);
    free_list(m_OutIOList, m_OutIOCount);
    free_list(m_InParameterList, m_InParameterCount);
    free_list(m_OutParameterList, m_OutParameterCount);
    free_list(m_LocalParameterList, m_LocalParameterCount);
}

int CKBehaviorPrototype::DeclareInput(CKSTRING name) {
    return append(m_InIOList, m_InIOCount, io(name, CK_BEHAVIORIO_IN));
}

int CKBehaviorPrototype::DeclareOutput(CKSTRING name) {
    return append(m_OutIOList, m_OutIOCount, io(name, CK_BEHAVIORIO_OUT));
}

int CKBehaviorPrototype::DeclareInParameter(CKSTRING name, CKGUID guid_type, CKSTRING defaultval) {
    return append(m_InParameterList, m_InParameterCount, parameter(name, guid_type, In, defaultval));
}

int CKBehaviorPrototype::DeclareInParameter(CKSTRING name, CKGUID guid_type, void* defaultval, int valsize) {
    return append(m_InParameterList, m_InParameterCount, parameter(name, guid_type, In, defaultval, valsize));
}

int CKBehaviorPrototype::DeclareOutParameter(CKSTRING name, CKGUID guid_type, CKSTRING defaultval) {
    return append(m_OutParameterList, m_OutParameterCount, parameter(name, guid_type, Out, defaultval));
}

int CKBehaviorPrototype::DeclareOutParameter(CKSTRING name, CKGUID guid_type, void* defaultval, int valsize) {
    return append(m_OutParameterList, m_OutParameterCount, parameter(name, guid_type, Out, defaultval, valsize));
}

// A setting is a local parameter whose description says so (Type 3); both go
// to the local list.
int CKBehaviorPrototype::DeclareLocalParameter(CKSTRING name, CKGUID guid_type, CKSTRING defaultval) {
    return append(m_LocalParameterList, m_LocalParameterCount, parameter(name, guid_type, Local, defaultval));
}

int CKBehaviorPrototype::DeclareSetting(CKSTRING name, CKGUID guid_type, CKSTRING defaultval) {
    return append(m_LocalParameterList, m_LocalParameterCount, parameter(name, guid_type, Setting, defaultval));
}

void CKBehaviorPrototype::SetGuid(CKGUID guid) { m_Guid = guid; }
CKGUID CKBehaviorPrototype::GetGuid() { return m_Guid; }
void CKBehaviorPrototype::SetFlags(CK_BEHAVIORPROTOTYPE_FLAGS flags) { m_bFlags = flags; }
void CKBehaviorPrototype::SetApplyToClassID(CK_CLASSID cid) { m_ApplyTo = cid; }
CK_CLASSID CKBehaviorPrototype::GetApplyToClassID() { return m_ApplyTo; }
void CKBehaviorPrototype::SetBehaviorFlags(CK_BEHAVIOR_FLAGS flags) { m_BehaviorFlags = flags; }
CK_BEHAVIOR_FLAGS CKBehaviorPrototype::GetBehaviorFlags() { return m_BehaviorFlags; }
CKBEHAVIORCALLBACKFCT CKBehaviorPrototype::GetBehaviorCallbackFct() { return m_CallbackFctPtr; }
void CKBehaviorPrototype::SetFunction(CKBEHAVIORFCT fct) { m_FctPtr = fct; }

void CKBehaviorPrototype::SetBehaviorCallbackFct(CKBEHAVIORCALLBACKFCT fct, CKDWORD CallbackMask, void* param) {
    m_CallbackFctPtr = fct;
    m_CallBackMask = CallbackMask;
    m_CallBackParam = param;
}
CKBEHAVIORFCT CKBehaviorPrototype::GetFunction() { return m_FctPtr; }
