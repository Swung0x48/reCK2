#pragma once

// The managers a context makes besides the parameter manager
// (graph-bytecode.md 8.6; n2-world.md W6, W7). Each registers itself in the
// context's manager table when it is made, as in CK (managers.cpp).

#include "CKAll.h"
#include "TimeManager.h"

namespace reck2::ck {

// For the plugins (plugins.cpp): a context is there; it goes.
void opened(CKContext* context);
void closed(CKContext* context);

// The TT Toolbox time manager, TT_Toolbox_RT/TimeManager.cpp compiled
// unchanged. This final class adds no member, only reCK2's access to the two
// protected fields the store owns (state::TtTime): Context::kernel writes
// them into the manager before a block call and reads them back after.
class TtTimeManager final : public TimeManager {
public:
    using TimeManager::TimeManager;

    bool& timing() { return m_Timing; }
    float& time() { return m_Time; }
};

// The input manager: IsKeyDown on the key bytes fed into the world area
// (managers.cpp), the one member a listed block calls (Key Event); every
// other member is fatal (fatal_stubs.cpp).
class InputManager final : public CKInputManager {
public:
    explicit InputManager(CKContext* context);

    CKBOOL IsKeyDown(CKDWORD iKey, CKDWORD* oStamp) override;

    void EnableKeyboardRepetition(CKBOOL iEnable) override;
    CKBOOL IsKeyboardRepetitionEnabled() override;
    CKBOOL IsKeyUp(CKDWORD iKey) override;
    CKBOOL IsKeyToggled(CKDWORD iKey, CKDWORD* oStamp) override;
    int GetKeyName(CKDWORD iKey, char* oKeyName) override;
    CKDWORD GetKeyFromName(CKSTRING iKeyName) override;
    unsigned char* GetKeyboardState() override;
    CKBOOL IsKeyboardAttached() override;
    int GetNumberOfKeyInBuffer() override;
    int GetKeyFromBuffer(int i, CKDWORD& oKey, CKDWORD* oTimeStamp) override;
    CKBOOL IsMouseButtonDown(CK_MOUSEBUTTON iButton) override;
    CKBOOL IsMouseClicked(CK_MOUSEBUTTON iButton) override;
    CKBOOL IsMouseToggled(CK_MOUSEBUTTON iButton) override;
    void GetMouseButtonsState(CKBYTE oStates[4]) override;
    void GetMousePosition(Vx2DVector& oPosition, CKBOOL iAbsolute) override;
    void GetMouseRelativePosition(VxVector& oPosition) override;
    CKBOOL IsMouseAttached() override;
    CKBOOL IsJoystickAttached(int iJoystick) override;
    void GetJoystickPosition(int iJoystick, VxVector* oPosition) override;
    void GetJoystickRotation(int iJoystick, VxVector* oRotation) override;
    void GetJoystickSliders(int iJoystick, Vx2DVector* oPosition) override;
    void GetJoystickPointOfViewAngle(int iJoystick, float* oAngle) override;
    CKDWORD GetJoystickButtonsState(int iJoystick) override;
    CKBOOL IsJoystickButtonDown(int iJoystick, int iButton) override;
    void Pause(CKBOOL pause) override;
    void ShowCursor(CKBOOL iShow) override;
    CKBOOL GetCursorVisibility() override;
    VXCURSOR_POINTER GetSystemCursor() override;
    void SetSystemCursor(VXCURSOR_POINTER cursor) override;
};

// The collision manager: BoxBoxIntersection (collision.cpp); every other
// member is fatal (fatal_stubs.cpp).
class CollisionManager final : public CKCollisionManager {
public:
    explicit CollisionManager(CKContext* context);

    CKBOOL BoxBoxIntersection(CK3dEntity* ent1, CKBOOL hiera1, CKBOOL local1, CK3dEntity* ent2, CKBOOL hiera2,
                              CKBOOL local2) override;

    void AddObstacle(CK3dEntity* ent, CKBOOL moving, CK_GEOMETRICPRECISION precision, CKBOOL hiera) override;
    int AddObstaclesByName(CKLevel* level, CKSTRING substring, CKBOOL moving, CK_GEOMETRICPRECISION precision,
                           CKBOOL hiera) override;
    void RemoveObstacle(CK3dEntity* ent) override;
    void RemoveAllObstacles(CKBOOL level) override;
    CKBOOL IsObstacle(CK3dEntity* ent, CKBOOL moving) override;
    int GetFixedObstacleCount(CKBOOL level) override;
    CK3dEntity* GetFixedObstacle(int pos, CKBOOL level) override;
    int GetMovingObstacleCount(CKBOOL level) override;
    CK3dEntity* GetMovingObstacle(int pos, CKBOOL level) override;
    int GetObstacleCount(CKBOOL level) override;
    CK3dEntity* GetObstacle(int pos, CKBOOL level) override;
    CKBOOL DetectCollision(CK3dEntity* ent, CK_GEOMETRICPRECISION precis_level, int replacementPrecision,
                           int detectionPrecision, CK_IMPACTINFO impactFlags, ImpactDesc* imp) override;
    CKBOOL ObstacleBetween(const VxVector& pos, const VxVector& endpos, float width, float height) override;
    CKBOOL BoxFaceIntersection(CK3dEntity* ent1, CKBOOL hiera1, CKBOOL local1, CK3dEntity* ent2) override;
    CKBOOL FaceFaceIntersection(CK3dEntity* ent1, CK3dEntity* ent2) override;
    CKBOOL IsInCollision(CK3dEntity* ent, CK_GEOMETRICPRECISION precis_level1, CK3dEntity* ent2,
                         CK_GEOMETRICPRECISION precis_level2) override;
    CK3dEntity* IsInCollisionWithHierarchy(CK3dEntity* ent, CK_GEOMETRICPRECISION precis_level1, CK3dEntity* ent2,
                                           CK_GEOMETRICPRECISION precis_level2) override;
    CKBOOL IsHierarchyInCollisionWithHierarchy(CK3dEntity* ent, CK_GEOMETRICPRECISION precis_level1, CK3dEntity* ent2,
                                               CK_GEOMETRICPRECISION precis_level2, CK3dEntity** sub,
                                               CK3dEntity** subob) override;
};

}  // namespace reck2::ck
