// The managers (graph-bytecode.md 8.6; n2-world.md W6): CKBaseManager, the
// context's manager table, and reCK2's input manager. The TT Toolbox time
// manager is the pinned TimeManager.cpp itself (managers.hpp).

#include "managers.hpp"

#include <cstdint>
#include <optional>
#include <string>

#include "handles.hpp"
#include "reck2/ck/context.hpp"

// CKBaseManager.cpp: the name is a copy. The reference's destructor also takes
// the manager out of the context's tables when the context is not being
// started; reCK2's managers live as long as their context, which owns them.
CKBaseManager::CKBaseManager(CKContext* Context, CKGUID guid, CKSTRING Name)
    : m_ManagerGuid(guid), m_ManagerName(CKStrdup(Name)), m_Context(Context), m_ProcessingTime(0.0f) {}

CKBaseManager::~CKBaseManager() {
    delete[] m_ManagerName;
}

// CKContext.cpp RegisterNewManager: a GUID already in the table keeps the
// first manager. CK also lists the later one as inactive, rebuilds its sorted
// manager lists and, when the context asks for it, starts the new manager
// (OnCKInit); reCK2 has no inactive or sorted lists and starts no manager.
CKERROR CKContext::RegisterNewManager(CKBaseManager* manager) {
    if (!manager)
        return CKERR_INVALIDPARAMETER;
    return reck2::ck::context_of(*this).add_manager(*manager) ? CK_OK : CKERR_ALREADYPRESENT;
}

// CKContext.cpp GetManagerByGuid: the manager of the GUID in the table, NULL
// when it has none. Unlike CK, NULL also for a manager the trace build has but
// reCK2 does not; no block of this step asks for one (graph-bytecode.md 8.6
// says what a new block's row must check).
CKBaseManager* CKContext::GetManagerByGuid(CKGUID guid) {
    return reck2::ck::context_of(*this).manager(guid);
}

namespace reck2::ck {

bool Context::add_manager(CKBaseManager& manager) {
    return managers_.emplace(manager.GetGuid(), &manager).second;
}

CKBaseManager* Context::manager(CKGUID guid) const {
    const auto it = managers_.find(guid);
    return it == managers_.end() ? nullptr : it->second;
}

InputManager::InputManager(CKContext* context) : CKInputManager(context, "Input Manager") {
    context->RegisterNewManager(this);
}

// The trace build is headless; its input manager is BallanceMMO's
// null_input_manager (BallanceMMOServer/sim/null_managers.cpp IsKeyDown): a
// key code of 256 or more is not down, else the key is down when its byte has
// KS_PRESSED (CKInputManager.h). The byte is the one fed into the world area
// before the call (key, feed only). A key no byte was fed for is fatal, never
// "up", as a CK_ID without a record is. A time stamp is fatal too: the world
// area has none, and Key Event passes none.
CKBOOL InputManager::IsKeyDown(CKDWORD iKey, CKDWORD* oStamp) {
    if (oStamp)
        fatal("CKInputManager::IsKeyDown with a time stamp");
    if (iKey >= 256)
        return FALSE;
    const std::optional<std::uint8_t> state = world_of(m_Context).key(iKey);
    if (!state) {
        const std::string what = "key " + std::to_string(iKey) + " has no key record";
        fatal(what.c_str());
    }
    return (*state & KS_PRESSED) != 0;
}

}  // namespace reck2::ck
