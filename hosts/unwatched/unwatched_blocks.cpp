#include "unwatched_blocks.h"

#include <cstring>

#include "CKAll.h"
#include "Interface/CKFontManager.h"
#include "ParticleGuids.h"
#include "ParticleManager.h"

// TT Sky's own state, as the snapshots read it (Sky.cpp, BallanceTASStudio's patch 0009).
struct BtsSkyImage {
    int exists;
    float effect;
    VxMatrix projmat;
    CK_ID entity, orientation;
    int is_on;
};
void BtsSkyGet(CKBehavior *block, BtsSkyImage *out);

namespace unwatched {
namespace {

// One input, one output, but like the original it does nothing at all, and keeps its input, without a target.
int nop_on_target(const CKBehaviorContext &context) {
    CKBehavior *block = context.Behavior;
    if (!block->GetTarget()) return CKBR_OWNERERROR;
    block->ActivateInput(0, FALSE);
    block->ActivateOutput(0);
    return CKBR_OK;
}

// A block that is switched on and off. In the frames between it only goes on, as long as the original would; the original
// itself handles the frame it is triggered in (its outputs, the objects it makes) and the one in which it gives up.
template <bool (*GoesOn)(const CKBehaviorContext &)>
int work_when_triggered(const CKBehaviorContext &context) {
    CKBehavior *block = context.Behavior;
    bool triggered = false;
    for (int i = 0; i < block->GetInputCount(); ++i) triggered |= block->IsInputActive(i) != FALSE;
    if (!triggered && GoesOn(context)) return CKBR_ACTIVATENEXTFRAME;
    return CKGetPrototypeFromGuid(block->GetPrototypeGuid())->GetFunction()(context);
}

bool text(const CKBehaviorContext &) { return true; }
bool shadow(const CKBehaviorContext &context) { return context.CurrentRenderContext && context.Behavior->GetTarget(); }
bool sky(const CKBehaviorContext &context) {   // its entity goes when the script is deactivated: restart, quit
    BtsSkyImage image;
    BtsSkyGet(context.Behavior, &image);
    return image.entity != 0;
}
bool proximity(const CKBehaviorContext &context) {
    CKBehavior *block = context.Behavior;
    return block->GetInputParameterObject(0) && block->GetInputParameterObject(1) && block->GetInputParameterObject(4);
}

// A particle block that never has a particle: On goes on, Off ends at once. No script uses its Freeze input.
int no_particles(const CKBehaviorContext &context) {
    CKBehavior *block = context.Behavior;
    for (int i = 0; i < 2; ++i)   // On, Off
        if (block->IsInputActive(i)) {
            block->ActivateInput(i, FALSE);
            block->ActivateOutput(i);
            return i == 0 ? CKBR_ACTIVATENEXTFRAME : CKBR_OK;
        }
    return CKBR_ACTIVATENEXTFRAME;
}

const CKGUID kNop(0x302561c4, 0x0d282980);

struct row {
    CKGUID block;
    CKBEHAVIORFCT stand_in;    // null: the function of Virtools' own Nop
    const char *scripts[2];    // only in these root scripts; none: everywhere
};

// Every row was checked in the block's source: what it writes, and that nothing but drawing, sound or another block of
// this table reads it. Blocks looked at and kept are listed in hosts/README.md. The one place where a stand-in fires an
// output and the original would not: TT_TextureSine with a mesh that has no texture coordinates.
const row kTable[] = {
    // Sound. Gain, pitch and pan are read back only by TT_GetSoundProperties, which feeds these three blocks.
    {CKGUID(0x33613f21, 0x776b185b), nullptr, {}},               // Volume Control
    {CKGUID(0x7b7c731e, 0x175b27a3), nullptr, {}},               // Pitch Control
    {CKGUID(0x6a5f17af, 0x63480864), nullptr, {}},               // Panning Control
    {CKGUID(0x00283a35, 0x38ef6b48), nullptr, {}},               // Play Sound Instance: a sound source, no CK object
    {CKGUID(0x38571b61, 0x64cd2174), work_when_triggered<proximity>, {}},   // TT ProximityVolumeControl: a gain every frame

    // Colours, textures, texture coordinates, lights: written, never read by a script.
    {CKGUID(0xd1d1d1d1, 0x30303030), nullptr, {}},               // Set Emissive
    {CKGUID(0xe1e1e1e1, 0x1e1e1e1e), nop_on_target, {}},         // Set Diffuse
    {CKGUID(0xeb123eb5, 0x5be321be), nullptr, {}},               // Set Texture
    {CKGUID(0xf11d010a, 0xfb1d010a), nullptr, {}},               // Texture Scroller
    {CKGUID(0x009c1208, 0x3a8d779e), nop_on_target, {}},         // TT_TextureSine: its own clock stops too
    {CKGUID(0x32115590, 0x78951230), nop_on_target, {}},         // Set Light Color

    // Poses. Other scripts move bodies and reference frames with these blocks: only where the object is a picture, the
    // fan's rotor, the lightning sphere and the extra life's sphere. No other block names them, only Show and Hide.
    {CKGUID(0xffffffee, 0xeeffffff), nop_on_target, {"P_Modul_18_Particle Script", "Ball_LightningSphere"}},   // Rotate
    {CKGUID(0x41236987, 0xa54a87a6), nop_on_target, {"P_Extra_Life Anim Script", "Ball_LightningSphere"}},     // Scale
    {CKGUID(0xe456e78a, 0x456789aa), nullptr, {"P_Extra_Life Anim Script"}},                                   // Set Position

    // Switched on and off; in the frames between they hand a callback to the renderer or move the sky.
    {CKGUID(0x055b29fe, 0x662d5ca0), work_when_triggered<text>, {}},     // 2D Text
    {CKGUID(0x7f0517c2, 0x52cc76bb), work_when_triggered<shadow>, {}},   // TT Simple Shadow: On makes a material
    {CKGUID(0x36691920, 0x3b261630), work_when_triggered<sky>, {}},      // TT Sky: On makes a mesh and an entity

    // Particles, only with PARTICLES_NONE: with the other two the blocks stay the original's and the particle manager
    // lets the particles age unseen. When the last particle is dead the block ends; that frame hangs on the draws.
    {POINTSYSTEM_GUID, no_particles, {}},
    {PLANARSYSTEM_GUID, no_particles, {}},
    {SPHERICALSYSTEM_GUID, no_particles, {}},
    {TIMEPOINTSYSTEM_GUID, no_particles, {}},
};

// The root scripts that skip() leaves out. One is here when nothing it writes is read by a script outside this list,
// except by one whose own outputs lead nowhere, and it takes no random number, sends no message, starts no script, makes
// and deletes no object. That exception is Ball_LightningSphere: it asks whether Misc_Lightning still plays, which
// Sound_Manager also stops, and may stay active for longer. Those looked at and left out: docs/measurements/script-strip.md.
const char *const kSkipped[] = {
    "Sound_Manager",              // rolling, hits, effects: waits for messages and touches, sets gains, plays
    "P_Extra_Life Anim Script",   // the extra life's sphere swings and glows, its shadow is shown
};

const CKGUID kManager(0x5be3a1c7, 0x2f904d68);

class manager : public CKBaseManager {
public:
    manager(CKContext *context, particles mode)
        : CKBaseManager(context, kManager, const_cast<CKSTRING>("Unwatched Blocks")), mode_(mode) {
        context->RegisterNewManager(this);
    }
    CKDWORD GetValidFunctionsMask() override { return CKMANAGER_FUNC_PostLoad; }

    // Every file loaded ends here, after the blocks' own load callbacks; loading sets a block's function anew.
    CKERROR PostLoad() override {
        replace(true);
        if (skips_) mark_skipped();
        return CK_OK;
    }

    void skip() { skips_ = true; }

    // The number of blocks whose function was not the stand-in.
    int replace(bool attach) {
        int found = 0;
        const XObjectPointerArray &blocks = m_Context->GetObjectListByType(CKCID_BEHAVIOR, TRUE);
        for (int i = 0; i < blocks.Size(); ++i) {
            auto *block = static_cast<CKBehavior *>(blocks[i]);
            const CKBEHAVIORFCT stand_in = block->IsUsingFunction() ? stand_in_for(block) : nullptr;
            if (!stand_in || block->GetFunction() == stand_in) continue;
            ++found;
            if (attach) block->SetFunction(stand_in);
        }
        return found;
    }

private:
    void mark_skipped() {
        const XObjectPointerArray &blocks = m_Context->GetObjectListByType(CKCID_BEHAVIOR, TRUE);
        for (int i = 0; i < blocks.Size(); ++i) {
            auto *script = static_cast<CKBehavior *>(blocks[i]);
            if (script->GetType() != CKBEHAVIORTYPE_SCRIPT || !script->GetName()) continue;
            for (const char *name : kSkipped)
                if (!std::strcmp(script->GetName(), name)) script->ModifyFlags(CKBEHAVIOR_SKIPPED, 0);
        }
    }

    CKBEHAVIORFCT stand_in_for(CKBehavior *block) {
        const CKGUID guid = block->GetPrototypeGuid();
        for (const row &r : kTable) {
            if (guid != r.block || (r.scripts[0] && !in_script(block, r))) continue;
            if (r.stand_in == no_particles && mode_ != PARTICLES_NONE) continue;
            return r.stand_in ? r.stand_in : CKGetPrototypeFromGuid(kNop)->GetFunction();
        }
        return nullptr;
    }
    static bool in_script(CKBehavior *block, const row &r) {
        CKBehavior *script = block->GetOwnerScript();
        const char *name = script && script->GetName() ? script->GetName() : "";
        for (const char *wanted : r.scripts)
            if (wanted && !std::strcmp(name, wanted)) return true;
        return false;
    }

    particles mode_;
    bool skips_ = false;
};

manager *of(CKContext *context) { return static_cast<manager *>(context->GetManagerByGuid(kManager)); }

}  // namespace

void install(CKContext *context, particles mode) {
    if (of(context)) return;
    ParticleManager::GetManager(context)->SetUnseen(TRUE, mode == PARTICLES_DRAWS);
    new manager(context, mode);   // the context's from here on
}

void skip(CKContext *context) {
    of(context)->skip();
    if (auto *fonts = static_cast<CKFontManager *>(context->GetManagerByGuid(FONT_MANAGER_GUID))) fonts->SetNoMouse(TRUE);
}

int missed(CKContext *context) { return of(context) ? of(context)->replace(false) : 0; }

}  // namespace unwatched
