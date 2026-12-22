// FatalStubs (docs/impl/n1-handles.md, the rules of the round): CK functions
// the link needs that no step implements yet. Each one reports its name and
// ends the process; none returns. A step that implements one moves it out of
// this file. Today these are virtual functions of the handle classes and of
// the input and collision managers, which a vtable needs in every slot (the
// 3D entity's among them), the members the compiled blocks call only from
// callbacks this round does not send, and the world the operation library
// reaches (H8).
// reck2::ck::fatal is the same end for a call the library cannot answer as
// CK would (handles.hpp).

#include <cstdio>
#include <cstdlib>

#include "CKAll.h"
#include "handles.hpp"
#include "managers.hpp"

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

// CKGroup and CKDataArray (the group and array handles, group.cpp, array.cpp)
int CKGroup::CanBeHide() { fatal_stub("CKGroup::CanBeHide"); }
void CKGroup::Show(CK_OBJECT_SHOWOPTION) { fatal_stub("CKGroup::Show"); }
void CKGroup::AddToScene(CKScene*, CKBOOL) { fatal_stub("CKGroup::AddToScene"); }
void CKGroup::RemoveFromScene(CKScene*, CKBOOL) { fatal_stub("CKGroup::RemoveFromScene"); }
void CKGroup::PreSave(CKFile*, CKDWORD) { fatal_stub("CKGroup::PreSave"); }
CKStateChunk* CKGroup::Save(CKFile*, CKDWORD) { fatal_stub("CKGroup::Save"); }
CKERROR CKGroup::Load(CKStateChunk*, CKFile*) { fatal_stub("CKGroup::Load"); }
void CKGroup::PostLoad() { fatal_stub("CKGroup::PostLoad"); }
void CKGroup::PreDelete() { fatal_stub("CKGroup::PreDelete"); }
void CKGroup::CheckPreDeletion() { fatal_stub("CKGroup::CheckPreDeletion"); }
int CKGroup::GetMemoryOccupation() { fatal_stub("CKGroup::GetMemoryOccupation"); }
CKBOOL CKGroup::IsObjectUsed(CKObject*, CK_CLASSID) { fatal_stub("CKGroup::IsObjectUsed"); }
CKERROR CKGroup::PrepareDependencies(CKDependenciesContext&) { fatal_stub("CKGroup::PrepareDependencies"); }
CKERROR CKGroup::RemapDependencies(CKDependenciesContext&) { fatal_stub("CKGroup::RemapDependencies"); }
CKERROR CKGroup::Copy(CKObject&, CKDependenciesContext&) { fatal_stub("CKGroup::Copy"); }
void CKDataArray::PreSave(CKFile*, CKDWORD) { fatal_stub("CKDataArray::PreSave"); }
CKStateChunk* CKDataArray::Save(CKFile*, CKDWORD) { fatal_stub("CKDataArray::Save"); }
CKERROR CKDataArray::Load(CKStateChunk*, CKFile*) { fatal_stub("CKDataArray::Load"); }
void CKDataArray::PostLoad() { fatal_stub("CKDataArray::PostLoad"); }
void CKDataArray::CheckPreDeletion() { fatal_stub("CKDataArray::CheckPreDeletion"); }
void CKDataArray::CheckPostDeletion() { fatal_stub("CKDataArray::CheckPostDeletion"); }
int CKDataArray::GetMemoryOccupation() { fatal_stub("CKDataArray::GetMemoryOccupation"); }
CKBOOL CKDataArray::IsObjectUsed(CKObject*, CK_CLASSID) { fatal_stub("CKDataArray::IsObjectUsed"); }
CKERROR CKDataArray::PrepareDependencies(CKDependenciesContext&) { fatal_stub("CKDataArray::PrepareDependencies"); }
CKERROR CKDataArray::RemapDependencies(CKDependenciesContext&) { fatal_stub("CKDataArray::RemapDependencies"); }
CKERROR CKDataArray::Copy(CKObject&, CKDependenciesContext&) { fatal_stub("CKDataArray::Copy"); }

// The 3D entity handle (handles.hpp, entity.cpp): every member of CK3dEntity
// and CKRenderObject but those the listed blocks call (docs/spec/ck-api-map.tsv
// names the cut ones), and IsVisible, which the render engine computes from
// the parents' hide flags (RCK3dEntity::IsVisible) and no built block calls.
using reck2::ck::EntityHandle;
CKBOOL EntityHandle::IsVisible() { fatal_stub("CK3dEntity::IsVisible"); }
CKBOOL EntityHandle::IsInRenderContext(CKRenderContext*) { fatal_stub("CKRenderObject::IsInRenderContext"); }
CKBOOL EntityHandle::IsRootObject() { fatal_stub("CKRenderObject::IsRootObject"); }
CKBOOL EntityHandle::IsToBeRendered() { fatal_stub("CKRenderObject::IsToBeRendered"); }
void EntityHandle::SetZOrder(int) { fatal_stub("CKRenderObject::SetZOrder"); }
int EntityHandle::GetZOrder() { fatal_stub("CKRenderObject::GetZOrder"); }
CKBOOL EntityHandle::IsToBeRenderedLast() { fatal_stub("CKRenderObject::IsToBeRenderedLast"); }
CKBOOL EntityHandle::AddPreRenderCallBack(CK_RENDEROBJECT_CALLBACK, void*, CKBOOL) { fatal_stub("CKRenderObject::AddPreRenderCallBack"); }
CKBOOL EntityHandle::RemovePreRenderCallBack(CK_RENDEROBJECT_CALLBACK, void*) { fatal_stub("CKRenderObject::RemovePreRenderCallBack"); }
CKBOOL EntityHandle::SetRenderCallBack(CK_RENDEROBJECT_CALLBACK, void*) { fatal_stub("CKRenderObject::SetRenderCallBack"); }
CKBOOL EntityHandle::RemoveRenderCallBack() { fatal_stub("CKRenderObject::RemoveRenderCallBack"); }
CKBOOL EntityHandle::AddPostRenderCallBack(CK_RENDEROBJECT_CALLBACK, void*, CKBOOL) { fatal_stub("CKRenderObject::AddPostRenderCallBack"); }
CKBOOL EntityHandle::RemovePostRenderCallBack(CK_RENDEROBJECT_CALLBACK, void*) { fatal_stub("CKRenderObject::RemovePostRenderCallBack"); }
void EntityHandle::RemoveAllCallbacks() { fatal_stub("CKRenderObject::RemoveAllCallbacks"); }
CKBOOL EntityHandle::SetParent(CK3dEntity*, CKBOOL) { fatal_stub("CK3dEntity::SetParent"); }
CKBOOL EntityHandle::AddChild(CK3dEntity*, CKBOOL) { fatal_stub("CK3dEntity::AddChild"); }
CKBOOL EntityHandle::AddChildren(const XObjectPointerArray&, CKBOOL) { fatal_stub("CK3dEntity::AddChildren"); }
CKBOOL EntityHandle::RemoveChild(CK3dEntity*) { fatal_stub("CK3dEntity::RemoveChild"); }
CKBOOL EntityHandle::CheckIfSameKindOfHierarchy(CK3dEntity*, CKBOOL) const { fatal_stub("CK3dEntity::CheckIfSameKindOfHierarchy"); }
CK3dEntity* EntityHandle::HierarchyParser(CK3dEntity*) const { fatal_stub("CK3dEntity::HierarchyParser"); }
CKDWORD EntityHandle::GetFlags() const { fatal_stub("CK3dEntity::GetFlags"); }
void EntityHandle::SetFlags(CKDWORD) { fatal_stub("CK3dEntity::SetFlags"); }
void EntityHandle::SetPickable(CKBOOL) { fatal_stub("CK3dEntity::SetPickable"); }
CKBOOL EntityHandle::IsPickable() const { fatal_stub("CK3dEntity::IsPickable"); }
void EntityHandle::SetRenderChannels(CKBOOL) { fatal_stub("CK3dEntity::SetRenderChannels"); }
CKBOOL EntityHandle::AreRenderChannelsVisible() const { fatal_stub("CK3dEntity::AreRenderChannelsVisible"); }
CKBOOL EntityHandle::IsInViewFrustrum(CKRenderContext*, CKDWORD) { fatal_stub("CK3dEntity::IsInViewFrustrum"); }
CKBOOL EntityHandle::IsInViewFrustrumHierarchic(CKRenderContext*) { fatal_stub("CK3dEntity::IsInViewFrustrumHierarchic"); }
void EntityHandle::IgnoreAnimations(CKBOOL) { fatal_stub("CK3dEntity::IgnoreAnimations"); }
CKBOOL EntityHandle::AreAnimationIgnored() const { fatal_stub("CK3dEntity::AreAnimationIgnored"); }
CKBOOL EntityHandle::IsAllInsideFrustrum() const { fatal_stub("CK3dEntity::IsAllInsideFrustrum"); }
CKBOOL EntityHandle::IsAllOutsideFrustrum() const { fatal_stub("CK3dEntity::IsAllOutsideFrustrum"); }
void EntityHandle::SetRenderAsTransparent(CKBOOL) { fatal_stub("CK3dEntity::SetRenderAsTransparent"); }
CKDWORD EntityHandle::GetMoveableFlags() const { fatal_stub("CK3dEntity::GetMoveableFlags"); }
void EntityHandle::SetMoveableFlags(CKDWORD) { fatal_stub("CK3dEntity::SetMoveableFlags"); }
CKDWORD EntityHandle::ModifyMoveableFlags(CKDWORD, CKDWORD) { fatal_stub("CK3dEntity::ModifyMoveableFlags"); }
CKMesh* EntityHandle::GetCurrentMesh() const { fatal_stub("CK3dEntity::GetCurrentMesh"); }
CKMesh* EntityHandle::SetCurrentMesh(CKMesh*, CKBOOL) { fatal_stub("CK3dEntity::SetCurrentMesh"); }
int EntityHandle::GetMeshCount() const { fatal_stub("CK3dEntity::GetMeshCount"); }
CKMesh* EntityHandle::GetMesh(int) const { fatal_stub("CK3dEntity::GetMesh"); }
CKERROR EntityHandle::AddMesh(CKMesh*) { fatal_stub("CK3dEntity::AddMesh"); }
CKERROR EntityHandle::RemoveMesh(CKMesh*) { fatal_stub("CK3dEntity::RemoveMesh"); }
void EntityHandle::LookAt(const VxVector*, CK3dEntity*, CKBOOL) { fatal_stub("CK3dEntity::LookAt"); }
void EntityHandle::Rotate3f(float, float, float, float, CK3dEntity*, CKBOOL) { fatal_stub("CK3dEntity::Rotate3f"); }
void EntityHandle::Rotate(const VxVector*, float, CK3dEntity*, CKBOOL) { fatal_stub("CK3dEntity::Rotate"); }
void EntityHandle::Translate3f(float, float, float, CK3dEntity*, CKBOOL) { fatal_stub("CK3dEntity::Translate3f"); }
void EntityHandle::Translate(const VxVector*, CK3dEntity*, CKBOOL) { fatal_stub("CK3dEntity::Translate"); }
void EntityHandle::AddScale3f(float, float, float, CKBOOL, CKBOOL) { fatal_stub("CK3dEntity::AddScale3f"); }
void EntityHandle::AddScale(const VxVector*, CKBOOL, CKBOOL) { fatal_stub("CK3dEntity::AddScale"); }
void EntityHandle::SetPosition3f(float, float, float, CK3dEntity*, CKBOOL) { fatal_stub("CK3dEntity::SetPosition3f"); }
void EntityHandle::SetOrientation(const VxVector*, const VxVector*, const VxVector*, CK3dEntity*, CKBOOL) { fatal_stub("CK3dEntity::SetOrientation"); }
void EntityHandle::GetOrientation(VxVector*, VxVector*, VxVector*, CK3dEntity*) { fatal_stub("CK3dEntity::GetOrientation"); }
void EntityHandle::SetQuaternion(const VxQuaternion*, CK3dEntity*, CKBOOL, CKBOOL) { fatal_stub("CK3dEntity::SetQuaternion"); }
void EntityHandle::GetQuaternion(VxQuaternion*, CK3dEntity*) { fatal_stub("CK3dEntity::GetQuaternion"); }
void EntityHandle::SetScale3f(float, float, float, CKBOOL, CKBOOL) { fatal_stub("CK3dEntity::SetScale3f"); }
void EntityHandle::SetScale(const VxVector*, CKBOOL, CKBOOL) { fatal_stub("CK3dEntity::SetScale"); }
void EntityHandle::GetScale(VxVector*, CKBOOL) { fatal_stub("CK3dEntity::GetScale"); }
CKBOOL EntityHandle::ConstructWorldMatrix(const VxVector*, const VxVector*, const VxQuaternion*) { fatal_stub("CK3dEntity::ConstructWorldMatrix"); }
CKBOOL EntityHandle::ConstructWorldMatrixEx(const VxVector*, const VxVector*, const VxQuaternion*, const VxQuaternion*, float) { fatal_stub("CK3dEntity::ConstructWorldMatrixEx"); }
CKBOOL EntityHandle::ConstructLocalMatrix(const VxVector*, const VxVector*, const VxQuaternion*) { fatal_stub("CK3dEntity::ConstructLocalMatrix"); }
CKBOOL EntityHandle::ConstructLocalMatrixEx(const VxVector*, const VxVector*, const VxQuaternion*, const VxQuaternion*, float) { fatal_stub("CK3dEntity::ConstructLocalMatrixEx"); }
CKBOOL EntityHandle::Render(CKRenderContext*, CKDWORD) { fatal_stub("CK3dEntity::Render"); }
int EntityHandle::RayIntersection(const VxVector*, const VxVector*, VxIntersectionDesc*, CK3dEntity*, CK_RAYINTERSECTION) { fatal_stub("CK3dEntity::RayIntersection"); }
void EntityHandle::GetRenderExtents(VxRect&) const { fatal_stub("CK3dEntity::GetRenderExtents"); }
void EntityHandle::SetLocalMatrix(const VxMatrix&, CKBOOL) { fatal_stub("CK3dEntity::SetLocalMatrix"); }
void EntityHandle::SetWorldMatrix(const VxMatrix&, CKBOOL) { fatal_stub("CK3dEntity::SetWorldMatrix"); }
void EntityHandle::InverseTransform(VxVector*, const VxVector*, CK3dEntity*) const { fatal_stub("CK3dEntity::InverseTransform"); }
void EntityHandle::TransformVector(VxVector*, const VxVector*, CK3dEntity*) const { fatal_stub("CK3dEntity::TransformVector"); }
void EntityHandle::InverseTransformVector(VxVector*, const VxVector*, CK3dEntity*) const { fatal_stub("CK3dEntity::InverseTransformVector"); }
void EntityHandle::TransformMany(VxVector*, const VxVector*, int, CK3dEntity*) const { fatal_stub("CK3dEntity::TransformMany"); }
void EntityHandle::InverseTransformMany(VxVector*, const VxVector*, int, CK3dEntity*) const { fatal_stub("CK3dEntity::InverseTransformMany"); }
void EntityHandle::ChangeReferential(CK3dEntity*) { fatal_stub("CK3dEntity::ChangeReferential"); }
CKPlace* EntityHandle::GetReferencePlace() const { fatal_stub("CK3dEntity::GetReferencePlace"); }
void EntityHandle::AddObjectAnimation(CKObjectAnimation*) { fatal_stub("CK3dEntity::AddObjectAnimation"); }
void EntityHandle::RemoveObjectAnimation(CKObjectAnimation*) { fatal_stub("CK3dEntity::RemoveObjectAnimation"); }
CKObjectAnimation* EntityHandle::GetObjectAnimation(int) const { fatal_stub("CK3dEntity::GetObjectAnimation"); }
int EntityHandle::GetObjectAnimationCount() const { fatal_stub("CK3dEntity::GetObjectAnimationCount"); }
CKSkin* EntityHandle::CreateSkin() { fatal_stub("CK3dEntity::CreateSkin"); }
CKBOOL EntityHandle::DestroySkin() { fatal_stub("CK3dEntity::DestroySkin"); }
CKBOOL EntityHandle::UpdateSkin() { fatal_stub("CK3dEntity::UpdateSkin"); }
CKSkin* EntityHandle::GetSkin() const { fatal_stub("CK3dEntity::GetSkin"); }
CKBOOL EntityHandle::SetBoundingBox(const VxBbox*, CKBOOL) { fatal_stub("CK3dEntity::SetBoundingBox"); }
CKBOOL EntityHandle::GetBaryCenter(VxVector*) { fatal_stub("CK3dEntity::GetBaryCenter"); }
float EntityHandle::GetRadius() { fatal_stub("CK3dEntity::GetRadius"); }
const VxMatrix& EntityHandle::GetLastFrameMatrix() const { fatal_stub("CK3dEntity::GetLastFrameMatrix"); }
const VxBbox& EntityHandle::GetHierarchicalBox(CKBOOL) { fatal_stub("CK3dEntity::GetHierarchicalBox"); }

// reCK2's input manager (managers.hpp): every member of CKInputManager but
// IsKeyDown, the one a listed block calls (Key Event).
using reck2::ck::InputManager;
void InputManager::EnableKeyboardRepetition(CKBOOL) { fatal_stub("CKInputManager::EnableKeyboardRepetition"); }
CKBOOL InputManager::IsKeyboardRepetitionEnabled() { fatal_stub("CKInputManager::IsKeyboardRepetitionEnabled"); }
CKBOOL InputManager::IsKeyUp(CKDWORD) { fatal_stub("CKInputManager::IsKeyUp"); }
CKBOOL InputManager::IsKeyToggled(CKDWORD, CKDWORD*) { fatal_stub("CKInputManager::IsKeyToggled"); }
int InputManager::GetKeyName(CKDWORD, char*) { fatal_stub("CKInputManager::GetKeyName"); }
CKDWORD InputManager::GetKeyFromName(CKSTRING) { fatal_stub("CKInputManager::GetKeyFromName"); }
unsigned char* InputManager::GetKeyboardState() { fatal_stub("CKInputManager::GetKeyboardState"); }
CKBOOL InputManager::IsKeyboardAttached() { fatal_stub("CKInputManager::IsKeyboardAttached"); }
int InputManager::GetNumberOfKeyInBuffer() { fatal_stub("CKInputManager::GetNumberOfKeyInBuffer"); }
int InputManager::GetKeyFromBuffer(int, CKDWORD&, CKDWORD*) { fatal_stub("CKInputManager::GetKeyFromBuffer"); }
CKBOOL InputManager::IsMouseButtonDown(CK_MOUSEBUTTON) { fatal_stub("CKInputManager::IsMouseButtonDown"); }
CKBOOL InputManager::IsMouseClicked(CK_MOUSEBUTTON) { fatal_stub("CKInputManager::IsMouseClicked"); }
CKBOOL InputManager::IsMouseToggled(CK_MOUSEBUTTON) { fatal_stub("CKInputManager::IsMouseToggled"); }
void InputManager::GetMouseButtonsState(CKBYTE[4]) { fatal_stub("CKInputManager::GetMouseButtonsState"); }
void InputManager::GetMousePosition(Vx2DVector&, CKBOOL) { fatal_stub("CKInputManager::GetMousePosition"); }
void InputManager::GetMouseRelativePosition(VxVector&) { fatal_stub("CKInputManager::GetMouseRelativePosition"); }
CKBOOL InputManager::IsMouseAttached() { fatal_stub("CKInputManager::IsMouseAttached"); }
CKBOOL InputManager::IsJoystickAttached(int) { fatal_stub("CKInputManager::IsJoystickAttached"); }
void InputManager::GetJoystickPosition(int, VxVector*) { fatal_stub("CKInputManager::GetJoystickPosition"); }
void InputManager::GetJoystickRotation(int, VxVector*) { fatal_stub("CKInputManager::GetJoystickRotation"); }
void InputManager::GetJoystickSliders(int, Vx2DVector*) { fatal_stub("CKInputManager::GetJoystickSliders"); }
void InputManager::GetJoystickPointOfViewAngle(int, float*) { fatal_stub("CKInputManager::GetJoystickPointOfViewAngle"); }
CKDWORD InputManager::GetJoystickButtonsState(int) { fatal_stub("CKInputManager::GetJoystickButtonsState"); }
CKBOOL InputManager::IsJoystickButtonDown(int, int) { fatal_stub("CKInputManager::IsJoystickButtonDown"); }
void InputManager::Pause(CKBOOL) { fatal_stub("CKInputManager::Pause"); }
void InputManager::ShowCursor(CKBOOL) { fatal_stub("CKInputManager::ShowCursor"); }
CKBOOL InputManager::GetCursorVisibility() { fatal_stub("CKInputManager::GetCursorVisibility"); }
VXCURSOR_POINTER InputManager::GetSystemCursor() { fatal_stub("CKInputManager::GetSystemCursor"); }
void InputManager::SetSystemCursor(VXCURSOR_POINTER) { fatal_stub("CKInputManager::SetSystemCursor"); }

// reCK2's collision manager (managers.hpp): every member of
// CKCollisionManager but BoxBoxIntersection, the one a listed block calls.
using reck2::ck::CollisionManager;
void CollisionManager::AddObstacle(CK3dEntity*, CKBOOL, CK_GEOMETRICPRECISION, CKBOOL) { fatal_stub("CKCollisionManager::AddObstacle"); }
int CollisionManager::AddObstaclesByName(CKLevel*, CKSTRING, CKBOOL, CK_GEOMETRICPRECISION, CKBOOL) { fatal_stub("CKCollisionManager::AddObstaclesByName"); }
void CollisionManager::RemoveObstacle(CK3dEntity*) { fatal_stub("CKCollisionManager::RemoveObstacle"); }
void CollisionManager::RemoveAllObstacles(CKBOOL) { fatal_stub("CKCollisionManager::RemoveAllObstacles"); }
CKBOOL CollisionManager::IsObstacle(CK3dEntity*, CKBOOL) { fatal_stub("CKCollisionManager::IsObstacle"); }
int CollisionManager::GetFixedObstacleCount(CKBOOL) { fatal_stub("CKCollisionManager::GetFixedObstacleCount"); }
CK3dEntity* CollisionManager::GetFixedObstacle(int, CKBOOL) { fatal_stub("CKCollisionManager::GetFixedObstacle"); }
int CollisionManager::GetMovingObstacleCount(CKBOOL) { fatal_stub("CKCollisionManager::GetMovingObstacleCount"); }
CK3dEntity* CollisionManager::GetMovingObstacle(int, CKBOOL) { fatal_stub("CKCollisionManager::GetMovingObstacle"); }
int CollisionManager::GetObstacleCount(CKBOOL) { fatal_stub("CKCollisionManager::GetObstacleCount"); }
CK3dEntity* CollisionManager::GetObstacle(int, CKBOOL) { fatal_stub("CKCollisionManager::GetObstacle"); }
CKBOOL CollisionManager::DetectCollision(CK3dEntity*, CK_GEOMETRICPRECISION, int, int, CK_IMPACTINFO, ImpactDesc*) { fatal_stub("CKCollisionManager::DetectCollision"); }
CKBOOL CollisionManager::ObstacleBetween(const VxVector&, const VxVector&, float, float) { fatal_stub("CKCollisionManager::ObstacleBetween"); }
CKBOOL CollisionManager::BoxFaceIntersection(CK3dEntity*, CKBOOL, CKBOOL, CK3dEntity*) { fatal_stub("CKCollisionManager::BoxFaceIntersection"); }
CKBOOL CollisionManager::FaceFaceIntersection(CK3dEntity*, CK3dEntity*) { fatal_stub("CKCollisionManager::FaceFaceIntersection"); }
CKBOOL CollisionManager::IsInCollision(CK3dEntity*, CK_GEOMETRICPRECISION, CK3dEntity*, CK_GEOMETRICPRECISION) { fatal_stub("CKCollisionManager::IsInCollision"); }
CK3dEntity* CollisionManager::IsInCollisionWithHierarchy(CK3dEntity*, CK_GEOMETRICPRECISION, CK3dEntity*, CK_GEOMETRICPRECISION) { fatal_stub("CKCollisionManager::IsInCollisionWithHierarchy"); }
CKBOOL CollisionManager::IsHierarchyInCollisionWithHierarchy(CK3dEntity*, CK_GEOMETRICPRECISION, CK3dEntity*, CK_GEOMETRICPRECISION, CK3dEntity**, CK3dEntity**) { fatal_stub("CKCollisionManager::IsHierarchyInCollisionWithHierarchy"); }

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
CK_CLASSID CKGroup::GetCommonClassID() { fatal_stub("CKGroup::GetCommonClassID"); }
CKGUID CKDataArray::GetColumnParameterGuid(int) { fatal_stub("CKDataArray::GetColumnParameterGuid"); }
int CKDataArray::GetColumnCount() { fatal_stub("CKDataArray::GetColumnCount"); }
int CKDataArray::GetRowCount() { fatal_stub("CKDataArray::GetRowCount"); }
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
