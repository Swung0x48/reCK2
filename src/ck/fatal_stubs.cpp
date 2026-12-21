// FatalStubs (docs/impl/n1-handles.md, the rules of the round): CK functions
// the link needs that no step implements yet. Each one reports its name and
// ends the process; none returns. A step that implements one moves it out of
// this file. Today these are virtual functions of the handle classes, which a
// vtable needs in every slot, the members the compiled blocks call only
// from callbacks this round does not send, and the world the operation
// library reaches (H8). reck2::ck::fatal is the same end for a call the
// library cannot answer as CK would (handles.hpp).

#include <cstdio>
#include <cstdlib>

#include "CKAll.h"
#include "handles.hpp"

namespace reck2::ck {

void fatal(const char* what) {
    std::fprintf(stderr, "reck2: %s\n", what);
    std::fflush(stderr);
    std::abort();
}

}  // namespace reck2::ck

namespace {

[[noreturn]] void fatal_stub(const char* name) {
    char what[256];
    std::snprintf(what, sizeof what, "CK function not implemented in this build: %s", name);
    reck2::ck::fatal(what);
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

// CKBeObject (a world object, H9: only its last frame messages are real)
void CKBeObject::ApplyPatchForOlderVersion(int, CKFileObject*) { fatal_stub("CKBeObject::ApplyPatchForOlderVersion"); }
void CKBeObject::PreSave(CKFile*, CKDWORD) { fatal_stub("CKBeObject::PreSave"); }
CKStateChunk* CKBeObject::Save(CKFile*, CKDWORD) { fatal_stub("CKBeObject::Save"); }
CKERROR CKBeObject::Load(CKStateChunk*, CKFile*) { fatal_stub("CKBeObject::Load"); }
void CKBeObject::PreDelete() { fatal_stub("CKBeObject::PreDelete"); }
int CKBeObject::GetMemoryOccupation() { fatal_stub("CKBeObject::GetMemoryOccupation"); }
CKBOOL CKBeObject::IsObjectUsed(CKObject*, CK_CLASSID) { fatal_stub("CKBeObject::IsObjectUsed"); }
CKERROR CKBeObject::PrepareDependencies(CKDependenciesContext&) { fatal_stub("CKBeObject::PrepareDependencies"); }
CKERROR CKBeObject::RemapDependencies(CKDependenciesContext&) { fatal_stub("CKBeObject::RemapDependencies"); }
CKERROR CKBeObject::Copy(CKObject&, CKDependenciesContext&) { fatal_stub("CKBeObject::Copy"); }
void CKBeObject::AddToScene(CKScene*, CKBOOL) { fatal_stub("CKBeObject::AddToScene"); }
void CKBeObject::RemoveFromScene(CKScene*, CKBOOL) { fatal_stub("CKBeObject::RemoveFromScene"); }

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
void CKParameterLocal::PreDelete() { fatal_stub("CKParameterLocal::PreDelete"); }
CKStateChunk* CKParameterLocal::Save(CKFile*, CKDWORD) { fatal_stub("CKParameterLocal::Save"); }
CKERROR CKParameterLocal::Load(CKStateChunk*, CKFile*) { fatal_stub("CKParameterLocal::Load"); }
int CKParameterLocal::GetMemoryOccupation() { fatal_stub("CKParameterLocal::GetMemoryOccupation"); }
CKERROR CKParameterLocal::PrepareDependencies(CKDependenciesContext&) { fatal_stub("CKParameterLocal::PrepareDependencies"); }
CKERROR CKParameterLocal::RemapDependencies(CKDependenciesContext&) { fatal_stub("CKParameterLocal::RemapDependencies"); }
CKERROR CKParameterLocal::Copy(CKObject&, CKDependenciesContext&) { fatal_stub("CKParameterLocal::Copy"); }

// CKParameterOperation
void CKParameterOperation::PreSave(CKFile*, CKDWORD) { fatal_stub("CKParameterOperation::PreSave"); }
CKStateChunk* CKParameterOperation::Save(CKFile*, CKDWORD) { fatal_stub("CKParameterOperation::Save"); }
CKERROR CKParameterOperation::Load(CKStateChunk*, CKFile*) { fatal_stub("CKParameterOperation::Load"); }
void CKParameterOperation::PostLoad() { fatal_stub("CKParameterOperation::PostLoad"); }
void CKParameterOperation::PreDelete() { fatal_stub("CKParameterOperation::PreDelete"); }
int CKParameterOperation::GetMemoryOccupation() { fatal_stub("CKParameterOperation::GetMemoryOccupation"); }
CKBOOL CKParameterOperation::IsObjectUsed(CKObject*, CK_CLASSID) { fatal_stub("CKParameterOperation::IsObjectUsed"); }
CKERROR CKParameterOperation::PrepareDependencies(CKDependenciesContext&) {
    fatal_stub("CKParameterOperation::PrepareDependencies");
}
CKERROR CKParameterOperation::RemapDependencies(CKDependenciesContext&) {
    fatal_stub("CKParameterOperation::RemapDependencies");
}
CKERROR CKParameterOperation::Copy(CKObject&, CKDependenciesContext&) { fatal_stub("CKParameterOperation::Copy"); }

// Members the compiled blocks call only from callbacks this round does not
// send (edited, delete; H7 sends load only).
int CKBehavior::AddOutput(CKSTRING) { fatal_stub("CKBehavior::AddOutput"); }
CKERROR CKBehavior::DeleteOutput(int) { fatal_stub("CKBehavior::DeleteOutput"); }
CKParameterIn* CKBehavior::CreateInputParameter(CKSTRING, CKParameterType) { fatal_stub("CKBehavior::CreateInputParameter"); }
CKParameterIn* CKBehavior::CreateInputParameter(CKSTRING, CKGUID) { fatal_stub("CKBehavior::CreateInputParameter"); }
CKParameterIn* CKBehavior::RemoveInputParameter(int) { fatal_stub("CKBehavior::RemoveInputParameter"); }
CKParameterOut* CKBehavior::CreateOutputParameter(CKSTRING, CKParameterType) { fatal_stub("CKBehavior::CreateOutputParameter"); }
CKParameterOut* CKBehavior::RemoveOutputParameter(int) { fatal_stub("CKBehavior::RemoveOutputParameter"); }
CKParameterType CKParameter::GetType() { fatal_stub("CKParameter::GetType"); }
// Timer's and Linear Progression's load callbacks on an instance saved by an
// older version (none in the traces).
void CKBehavior::SetVersion(CKDWORD) { fatal_stub("CKBehavior::SetVersion"); }
void CKDestroyObject(CKObject*, CKDWORD, CKDependencies*) { fatal_stub("CKDestroyObject"); }
// Op's callback (DoOp.cpp): the edited message, and the load of an instance
// saved with two locals (none in the traces), which creates the third.
CKParameterLocal* CKBehavior::CreateLocalParameter(CKSTRING, CKGUID) { fatal_stub("CKBehavior::CreateLocalParameter"); }
CKObject* CKContext::CreateObject(CK_CLASSID, CKSTRING, CK_OBJECTCREATION_OPTIONS, CK_CREATIONMODE*) {
    fatal_stub("CKContext::CreateObject");
}
CKERROR CKContext::DestroyObject(CK_ID, CKDWORD, CKDependencies*) { fatal_stub("CKContext::DestroyObject"); }
CKERROR CKContext::DestroyObject(CKObject*, CKDWORD, CKDependencies*) { fatal_stub("CKContext::DestroyObject"); }
CKDWORD CKContext::SendInterfaceMessage(CKDWORD, CKDWORD, CKDWORD) { fatal_stub("CKContext::SendInterfaceMessage"); }
CKGUID CKParameterOperation::GetOperationGuid() { fatal_stub("CKParameterOperation::GetOperationGuid"); }
void CKParameterOperation::Reconstruct(CKSTRING, CKGUID, CKGUID, CKGUID, CKGUID) {
    fatal_stub("CKParameterOperation::Reconstruct");
}

// The world the operation library reaches (H8): objects, scenes, groups,
// arrays, sounds, curves, textures, the time and render managers. None of
// the operation functions RealOperations lists (blocks.cpp) calls these but
// on a division by zero (HandleDivByZero*), which its rule refuses; the
// oracle replay runs no other (the rest are played back). Anything else that
// evaluates an operation reaching the world ends here.
CKBOOL CKIsChildClassOf(CK_CLASSID, CK_CLASSID) { fatal_stub("CKIsChildClassOf"); }
CKObject* CKContext::GetObjectByNameAndParentClass(CKSTRING, CK_CLASSID, CKObject*) {
    fatal_stub("CKContext::GetObjectByNameAndParentClass");
}
CKLevel* CKContext::GetCurrentLevel() { fatal_stub("CKContext::GetCurrentLevel"); }
CKScene* CKContext::GetCurrentScene() { fatal_stub("CKContext::GetCurrentScene"); }
CKRenderContext* CKContext::GetPlayerRenderContext() { fatal_stub("CKContext::GetPlayerRenderContext"); }
CKRenderManager* CKContext::GetRenderManager() { fatal_stub("CKContext::GetRenderManager"); }
CKTimeManager* CKContext::GetTimeManager() { fatal_stub("CKContext::GetTimeManager"); }
CKERROR CKContext::OutputToConsoleEx(CKSTRING, ...) { fatal_stub("CKContext::OutputToConsoleEx"); }
CKObject* CKParameter::GetOwner() { fatal_stub("CKParameter::GetOwner"); }
CKBOOL CKBehavior::IsActive() { fatal_stub("CKBehavior::IsActive"); }
CKBOOL CKSceneObject::IsActiveInCurrentScene() { fatal_stub("CKSceneObject::IsActiveInCurrentScene"); }
CKBehavior* CKBeObject::GetScript(int) { fatal_stub("CKBeObject::GetScript"); }
int CKBeObject::GetScriptCount() { fatal_stub("CKBeObject::GetScriptCount"); }
CKBOOL CKBeObject::IsInGroup(CKGroup*) { fatal_stub("CKBeObject::IsInGroup"); }
CKScene* CKLevel::GetLevelScene() { fatal_stub("CKLevel::GetLevelScene"); }
CKBeObject* CKGroup::GetObject(int) { fatal_stub("CKGroup::GetObject"); }
int CKGroup::GetObjectCount() { fatal_stub("CKGroup::GetObjectCount"); }
CK_CLASSID CKGroup::GetCommonClassID() { fatal_stub("CKGroup::GetCommonClassID"); }
CK_ARRAYTYPE CKDataArray::GetColumnType(int) { fatal_stub("CKDataArray::GetColumnType"); }
CKGUID CKDataArray::GetColumnParameterGuid(int) { fatal_stub("CKDataArray::GetColumnParameterGuid"); }
int CKDataArray::GetColumnCount() { fatal_stub("CKDataArray::GetColumnCount"); }
int CKDataArray::GetRowCount() { fatal_stub("CKDataArray::GetRowCount"); }
CKUINTPTR* CKDataArray::GetElement(size_t, size_t) { fatal_stub("CKDataArray::GetElement"); }
CKBOOL CKDataArray::GetElementValue(int, int, void*) { fatal_stub("CKDataArray::GetElementValue"); }
float CK2dCurve::GetY(float) { fatal_stub("CK2dCurve::GetY"); }
CKERROR CK2dCurve::GetPos(float, Vx2DVector*) { fatal_stub("CK2dCurve::GetPos"); }
int CKBitmapData::GetCurrentSlot() { fatal_stub("CKBitmapData::GetCurrentSlot"); }
int CKBitmapData::GetSlotCount() { fatal_stub("CKBitmapData::GetSlotCount"); }
CKSTRING CKWaveSound::GetSoundFileName() { fatal_stub("CKWaveSound::GetSoundFileName"); }
CKERROR CKWaveSound::GetSoundFormat(CKWaveFormat&) { fatal_stub("CKWaveSound::GetSoundFormat"); }
int CKWaveSound::GetSoundLength() { fatal_stub("CKWaveSound::GetSoundLength"); }
CKBOOL CKWaveSound::GetLoopMode() { fatal_stub("CKWaveSound::GetLoopMode"); }
CKBOOL CKWaveSound::GetFileStreaming() { fatal_stub("CKWaveSound::GetFileStreaming"); }
CKBOOL CKWaveSound::IsPlaying() { fatal_stub("CKWaveSound::IsPlaying"); }
CKBOOL CKWaveSound::IsPaused() { fatal_stub("CKWaveSound::IsPaused"); }
float CKWaveSound::GetGain() { fatal_stub("CKWaveSound::GetGain"); }
float CKWaveSound::GetPitch() { fatal_stub("CKWaveSound::GetPitch"); }
float CKWaveSound::GetPan() { fatal_stub("CKWaveSound::GetPan"); }
int CKWaveSound::GetPlayedMs() { fatal_stub("CKWaveSound::GetPlayedMs"); }
void CKWaveSound::GetSound3DInformation(VxVector&, VxVector&, float&) {
    fatal_stub("CKWaveSound::GetSound3DInformation");
}
void CKWaveSound::GetCone(float*, float*, float*) { fatal_stub("CKWaveSound::GetCone"); }
void CKWaveSound::GetMinMaxDistance(float*, float*, CKDWORD*) { fatal_stub("CKWaveSound::GetMinMaxDistance"); }
void CKWaveSound::GetVelocity(VxVector&) { fatal_stub("CKWaveSound::GetVelocity"); }
CKBOOL XObjectArray::AddIfNotHere(CK_ID) { fatal_stub("XObjectArray::AddIfNotHere"); }
CKBOOL XObjectArray::FindObject(CKObject*) const { fatal_stub("XObjectArray::FindObject"); }
CKBOOL XObjectArray::RemoveObject(CKObject*) { fatal_stub("XObjectArray::RemoveObject"); }
CKObject* XObjectArray::GetObject(CKContext*, unsigned int) const { fatal_stub("XObjectArray::GetObject"); }
