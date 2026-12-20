// FatalStubs (docs/impl/n1-handles.md, the rules of the round): CK functions
// the link needs that no step implements yet. Each one reports its name and
// ends the process; none returns. A step that implements one moves it out of
// this file. Today these are virtual functions of the handle classes, which a
// vtable needs in every slot, and the members the compiled blocks call only
// from their callbacks (load, reset, edited; the callbacks come with H7).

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

// CKParameterIn
void CKParameterIn::PreSave(CKFile*, CKDWORD) { fatal_stub("CKParameterIn::PreSave"); }
CKStateChunk* CKParameterIn::Save(CKFile*, CKDWORD) { fatal_stub("CKParameterIn::Save"); }
CKERROR CKParameterIn::Load(CKStateChunk*, CKFile*) { fatal_stub("CKParameterIn::Load"); }
void CKParameterIn::PreDelete() { fatal_stub("CKParameterIn::PreDelete"); }
void CKParameterIn::CheckPreDeletion() { fatal_stub("CKParameterIn::CheckPreDeletion"); }
int CKParameterIn::GetMemoryOccupation() { fatal_stub("CKParameterIn::GetMemoryOccupation"); }
CKBOOL CKParameterIn::IsObjectUsed(CKObject*, CK_CLASSID) { fatal_stub("CKParameterIn::IsObjectUsed"); }
CKERROR CKParameterIn::PrepareDependencies(CKDependenciesContext&) { fatal_stub("CKParameterIn::PrepareDependencies"); }
CKERROR CKParameterIn::RemapDependencies(CKDependenciesContext&) { fatal_stub("CKParameterIn::RemapDependencies"); }
CKERROR CKParameterIn::Copy(CKObject&, CKDependenciesContext&) { fatal_stub("CKParameterIn::Copy"); }

// CKParameter
CKERROR CKParameter::SetStringValue(CKSTRING) { fatal_stub("CKParameter::SetStringValue"); }
int CKParameter::GetStringValue(char*, CKBOOL) { fatal_stub("CKParameter::GetStringValue"); }
void CKParameter::SetOwner(CKObject*) { fatal_stub("CKParameter::SetOwner"); }
void CKParameter::PreSave(CKFile*, CKDWORD) { fatal_stub("CKParameter::PreSave"); }
CKStateChunk* CKParameter::Save(CKFile*, CKDWORD) { fatal_stub("CKParameter::Save"); }
CKERROR CKParameter::Load(CKStateChunk*, CKFile*) { fatal_stub("CKParameter::Load"); }
void CKParameter::CheckPostDeletion() { fatal_stub("CKParameter::CheckPostDeletion"); }
int CKParameter::GetMemoryOccupation() { fatal_stub("CKParameter::GetMemoryOccupation"); }
CKBOOL CKParameter::IsObjectUsed(CKObject*, CK_CLASSID) { fatal_stub("CKParameter::IsObjectUsed"); }
CKERROR CKParameter::PrepareDependencies(CKDependenciesContext&) { fatal_stub("CKParameter::PrepareDependencies"); }
CKERROR CKParameter::RemapDependencies(CKDependenciesContext&) { fatal_stub("CKParameter::RemapDependencies"); }
CKERROR CKParameter::Copy(CKObject&, CKDependenciesContext&) { fatal_stub("CKParameter::Copy"); }

// CKParameterOut
int CKParameterOut::GetStringValue(char*, CKBOOL) { fatal_stub("CKParameterOut::GetStringValue"); }
void CKParameterOut::PreSave(CKFile*, CKDWORD) { fatal_stub("CKParameterOut::PreSave"); }
CKStateChunk* CKParameterOut::Save(CKFile*, CKDWORD) { fatal_stub("CKParameterOut::Save"); }
CKERROR CKParameterOut::Load(CKStateChunk*, CKFile*) { fatal_stub("CKParameterOut::Load"); }
void CKParameterOut::PreDelete() { fatal_stub("CKParameterOut::PreDelete"); }
void CKParameterOut::CheckPreDeletion() { fatal_stub("CKParameterOut::CheckPreDeletion"); }
int CKParameterOut::GetMemoryOccupation() { fatal_stub("CKParameterOut::GetMemoryOccupation"); }
CKBOOL CKParameterOut::IsObjectUsed(CKObject*, CK_CLASSID) { fatal_stub("CKParameterOut::IsObjectUsed"); }
CKERROR CKParameterOut::PrepareDependencies(CKDependenciesContext&) { fatal_stub("CKParameterOut::PrepareDependencies"); }
CKERROR CKParameterOut::RemapDependencies(CKDependenciesContext&) { fatal_stub("CKParameterOut::RemapDependencies"); }
CKERROR CKParameterOut::Copy(CKObject&, CKDependenciesContext&) { fatal_stub("CKParameterOut::Copy"); }

// CKParameterLocal
void CKParameterLocal::SetOwner(CKObject*) { fatal_stub("CKParameterLocal::SetOwner"); }
CKERROR CKParameterLocal::SetStringValue(CKSTRING) { fatal_stub("CKParameterLocal::SetStringValue"); }
void CKParameterLocal::PreDelete() { fatal_stub("CKParameterLocal::PreDelete"); }
CKStateChunk* CKParameterLocal::Save(CKFile*, CKDWORD) { fatal_stub("CKParameterLocal::Save"); }
CKERROR CKParameterLocal::Load(CKStateChunk*, CKFile*) { fatal_stub("CKParameterLocal::Load"); }
int CKParameterLocal::GetMemoryOccupation() { fatal_stub("CKParameterLocal::GetMemoryOccupation"); }
CKERROR CKParameterLocal::PrepareDependencies(CKDependenciesContext&) { fatal_stub("CKParameterLocal::PrepareDependencies"); }
CKERROR CKParameterLocal::RemapDependencies(CKDependenciesContext&) { fatal_stub("CKParameterLocal::RemapDependencies"); }
CKERROR CKParameterLocal::Copy(CKObject&, CKDependenciesContext&) { fatal_stub("CKParameterLocal::Copy"); }

// Members the compiled blocks call only from their callbacks (H7).
void CKBehavior::SetFunction(CKBEHAVIORFCT) { fatal_stub("CKBehavior::SetFunction"); }
CKDWORD CKBehavior::GetVersion() { fatal_stub("CKBehavior::GetVersion"); }
int CKBehavior::AddOutput(CKSTRING) { fatal_stub("CKBehavior::AddOutput"); }
CKERROR CKBehavior::DeleteOutput(int) { fatal_stub("CKBehavior::DeleteOutput"); }
CKParameterIn* CKBehavior::CreateInputParameter(CKSTRING, CKParameterType) { fatal_stub("CKBehavior::CreateInputParameter"); }
CKParameterIn* CKBehavior::RemoveInputParameter(int) { fatal_stub("CKBehavior::RemoveInputParameter"); }
CKParameterOut* CKBehavior::CreateOutputParameter(CKSTRING, CKParameterType) { fatal_stub("CKBehavior::CreateOutputParameter"); }
CKParameterOut* CKBehavior::RemoveOutputParameter(int) { fatal_stub("CKBehavior::RemoveOutputParameter"); }
void CKObject::SetName(CKSTRING, CKBOOL) { fatal_stub("CKObject::SetName"); }
CKParameterType CKParameter::GetType() { fatal_stub("CKParameter::GetType"); }
void CKParameter::SetType(CKParameterType) { fatal_stub("CKParameter::SetType"); }
void CKParameterIn::SetType(CKParameterType, CKBOOL, CKSTRING) { fatal_stub("CKParameterIn::SetType"); }
void CKParameterIn::SetGUID(CKGUID, CKBOOL, CKSTRING) { fatal_stub("CKParameterIn::SetGUID"); }
void CKDestroyObject(CKObject*, CKDWORD, CKDependencies*) { fatal_stub("CKDestroyObject"); }
