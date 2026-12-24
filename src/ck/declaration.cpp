// CKObjectDeclaration, what a building block's source describes itself with (its FillBehavior...Decl function), and
// the two Create functions beside it, as in CKObjectDeclaration.cpp and CKGlobals.cpp. CKBehaviorPrototype is in
// src/classes.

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

CKBehaviorPrototype* CreateCKBehaviorPrototype(CKSTRING Name) {
    return new CKBehaviorPrototype(Name);
}
