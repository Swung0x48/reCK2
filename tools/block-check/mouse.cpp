// The null input manager with a mouse: its class is final and has no other
// door, so its source is compiled here with that word taken out, everything it
// includes already read.

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <vector>

#include "CKAll.h"
#include "sim/null_managers.hpp"
#include "world.hpp"

#define final
#include "sim/null_managers.cpp"
#undef final

namespace block_check {

namespace {

class Manager : public bmmo::sim::null_input_manager {
public:
    using null_input_manager::null_input_manager;
    CKBOOL IsMouseButtonDown(CK_MOUSEBUTTON button) override { return mouse.down[button]; }
    CKBOOL IsMouseAttached() override { return TRUE; }
    CKBOOL GetCursorVisibility() override { return TRUE; }
    void GetMousePosition(Vx2DVector& position, CKBOOL) override { position = mouse.position; }
    void GetMouseRelativePosition(VxVector& position) override { position.Set(0.0f, 0.0f, mouse.wheel); }

    Mouse mouse{};
};

// In the place of the null manager, which brings the types and operations.
CKERROR create(CKContext* context) {
    new Manager(context);
    const CKERROR error = bmmo::sim::null_input_manager_plugin_info(0)->m_InitInstanceFct(context);
    CKBaseManager* const second = context->m_InactiveManagers[0];  // or a cleared context would let it take over
    context->m_InactiveManagers.Clear();
    delete second;
    return error;
}

}  // namespace

CKPluginInfo* input_plugin_info(int) {
    static CKPluginInfo info = *bmmo::sim::null_input_manager_plugin_info(0);
    info.m_InitInstanceFct = create;
    return &info;
}

Mouse& mouse(CKContext* context) {
    return static_cast<Manager*>(context->GetManagerByGuid(INPUT_MANAGER_GUID))->mouse;
}

}  // namespace block_check
