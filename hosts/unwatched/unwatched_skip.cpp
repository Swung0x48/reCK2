#include "unwatched_skip.h"

#include <cstring>

#include "CKAll.h"
#include "Interface/CKFontManager.h"

namespace unwatched {
namespace {

// A script is here when nothing it writes is read by a script outside this table, and it takes no random number, sends no
// message, starts no script, makes and deletes no object. Those looked at and left out are listed with the reason in
// reCK2's docs/measurements/script-strip.md.
const char *const kScripts[] = {
    "Sound_Manager",              // rolling, hits, effects: waits for messages and touches, sets gains, plays
    "P_Extra_Life Anim Script",   // the extra life's sphere swings and glows, its shadow is shown
};

const CKGUID kManager(0x3f6a1d25, 0x71c80e94);

class manager : public CKBaseManager {
public:
    explicit manager(CKContext *context)
        : CKBaseManager(context, kManager, const_cast<CKSTRING>("Unwatched Scripts")) {
        context->RegisterNewManager(this);
    }
    CKDWORD GetValidFunctionsMask() override { return CKMANAGER_FUNC_PostLoad; }

    CKERROR PostLoad() override {
        const XObjectPointerArray &blocks = m_Context->GetObjectListByType(CKCID_BEHAVIOR, TRUE);
        for (int i = 0; i < blocks.Size(); ++i) {
            auto *script = static_cast<CKBehavior *>(blocks[i]);
            if (script->GetType() == CKBEHAVIORTYPE_SCRIPT && listed(script->GetName()))
                script->ModifyFlags(CKBEHAVIOR_SKIPPED, 0);
        }
        return CK_OK;
    }

private:
    static bool listed(const char *name) {
        for (const char *script : kScripts)
            if (name && !std::strcmp(name, script)) return true;
        return false;
    }
};

}  // namespace

void skip(CKContext *context) {
    if (context->GetManagerByGuid(kManager)) return;
    static_cast<CKFontManager *>(context->GetManagerByGuid(FONT_MANAGER_GUID))->SetNoMouse(TRUE);
    new manager(context);   // the context's from here on
}

}  // namespace unwatched
