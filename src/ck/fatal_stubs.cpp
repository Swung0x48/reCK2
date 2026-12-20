// FatalStubs (docs/impl/n1-handles.md, the rules of the round): CK functions
// the link needs that no step implements yet. Each one reports its name and
// ends the process; none returns. A step that implements one moves it out of
// this file. Two groups:
// - virtual functions of the handle classes: a vtable needs every slot;
// - members the compiled building blocks call (Binary Switch: H4).

#include <cstdio>
#include <cstdlib>

#include "CKAll.h"

namespace {

[[noreturn]] void fatal_stub(const char* name) {
    std::fprintf(stderr, "reck2: CK function not implemented in this build: %s\n", name);
    std::fflush(stderr);
    std::abort();
}

}  // namespace

// CKObject
void CKObject::Show(CK_OBJECT_SHOWOPTION) { fatal_stub("CKObject::Show"); }
CKBOOL CKObject::IsHiddenByParent() { fatal_stub("CKObject::IsHiddenByParent"); }
int CKObject::CanBeHide() { fatal_stub("CKObject::CanBeHide"); }
void CKObject::PreSave(CKFile*, CKDWORD) { fatal_stub("CKObject::PreSave"); }
CKStateChunk* CKObject::Save(CKFile*, CKDWORD) { fatal_stub("CKObject::Save"); }
CKERROR CKObject::Load(CKStateChunk*, CKFile*) { fatal_stub("CKObject::Load"); }
void CKObject::PostLoad() { fatal_stub("CKObject::PostLoad"); }
void CKObject::PreDelete() { fatal_stub("CKObject::PreDelete"); }
void CKObject::CheckPreDeletion() { fatal_stub("CKObject::CheckPreDeletion"); }
void CKObject::CheckPostDeletion() { fatal_stub("CKObject::CheckPostDeletion"); }
int CKObject::GetMemoryOccupation() { fatal_stub("CKObject::GetMemoryOccupation"); }
CKBOOL CKObject::IsObjectUsed(CKObject*, CK_CLASSID) { fatal_stub("CKObject::IsObjectUsed"); }
CKERROR CKObject::PrepareDependencies(CKDependenciesContext&) { fatal_stub("CKObject::PrepareDependencies"); }
CKERROR CKObject::RemapDependencies(CKDependenciesContext&) { fatal_stub("CKObject::RemapDependencies"); }
CKERROR CKObject::Copy(CKObject&, CKDependenciesContext&) { fatal_stub("CKObject::Copy"); }

// CKSceneObject
int CKSceneObject::GetMemoryOccupation() { fatal_stub("CKSceneObject::GetMemoryOccupation"); }
void CKSceneObject::AddToScene(CKScene*, CKBOOL) { fatal_stub("CKSceneObject::AddToScene"); }
void CKSceneObject::RemoveFromScene(CKScene*, CKBOOL) { fatal_stub("CKSceneObject::RemoveFromScene"); }

// CKBehavior
void CKBehavior::PreSave(CKFile*, CKDWORD) { fatal_stub("CKBehavior::PreSave"); }
CKStateChunk* CKBehavior::Save(CKFile*, CKDWORD) { fatal_stub("CKBehavior::Save"); }
CKERROR CKBehavior::Load(CKStateChunk*, CKFile*) { fatal_stub("CKBehavior::Load"); }
void CKBehavior::PostLoad() { fatal_stub("CKBehavior::PostLoad"); }
void CKBehavior::PreDelete() { fatal_stub("CKBehavior::PreDelete"); }
int CKBehavior::GetMemoryOccupation() { fatal_stub("CKBehavior::GetMemoryOccupation"); }
CKBOOL CKBehavior::IsObjectUsed(CKObject*, CK_CLASSID) { fatal_stub("CKBehavior::IsObjectUsed"); }
CKERROR CKBehavior::PrepareDependencies(CKDependenciesContext&) { fatal_stub("CKBehavior::PrepareDependencies"); }
CKERROR CKBehavior::RemapDependencies(CKDependenciesContext&) { fatal_stub("CKBehavior::RemapDependencies"); }
CKERROR CKBehavior::Copy(CKObject&, CKDependenciesContext&) { fatal_stub("CKBehavior::Copy"); }

// Called by Binary Switch's function (BinarySwitch.cpp), which runs from H4.
void CKBehavior::ActivateInput(int, CKBOOL) { fatal_stub("CKBehavior::ActivateInput"); }
void CKBehavior::ActivateOutput(int, CKBOOL) { fatal_stub("CKBehavior::ActivateOutput"); }
CKERROR CKBehavior::GetInputParameterValue(int, void*) { fatal_stub("CKBehavior::GetInputParameterValue"); }
