#include "unwatched_blocks.h"

#include <algorithm>
#include <cstring>
#include <utility>
#include <vector>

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

// TT Set Dynamic Position lets one object follow another. A camera that follows changes only the picture. Where a key pushes
// hangs on Cam_OrientRef: the camera's follow does not move it, the follow of Cam_Target does, in the last digits, and so
// runs, like every one whose target is no camera (docs/measurements/script-replay-tier.md).
bool moves_camera(CKBehavior *block) { return CKIsChildClassOf(block->GetTarget(), CKCID_CAMERA) != FALSE; }

// Asks again: the target may have changed since the block was replaced.
int camera_stays(const CKBehaviorContext &context) {
    CKBehavior *block = context.Behavior;
    if (!moves_camera(block))
        return CKGetPrototypeFromGuid(block->GetPrototypeGuid())->GetFunction()(context);
    for (int i = 0; i < 2; ++i)   // On, Off
        if (block->IsInputActive(i)) {
            block->ActivateInput(i, FALSE);
            block->ActivateOutput(i);
        }
    return CKBR_OK;
}

// A block that takes its triggers and never fires: what hangs on it does not start.
int never(const CKBehaviorContext &context) {
    CKBehavior *block = context.Behavior;
    for (int i = 0; i < block->GetInputCount(); ++i) block->ActivateInput(i, FALSE);
    return CKBR_OK;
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
    const char *graphs[2];     // only inside graphs of these names, a root script or one in it; none: everywhere
    bool replay = false;       // only in the REPLAY tier
    bool (*only)(CKBehavior *) = nullptr;   // only blocks it says yes to after a load; the others keep their kernel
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

    // Only for a replay. Particles: in the other tiers the blocks stay the original's and the particle manager lets the
    // particles age unseen. When the last particle is dead the block ends; that frame hangs on the draws.
    {POINTSYSTEM_GUID, no_particles, {}, true},
    {PLANARSYSTEM_GUID, no_particles, {}, true},
    {SPHERICALSYSTEM_GUID, no_particles, {}, true},
    {TIMEPOINTSYSTEM_GUID, no_particles, {}, true},
    {CKGUID(0x0fd4755f, 0x7de22dc8), camera_stays, {}, true, moves_camera},   // TT Set Dynamic Position
    {CKGUID(0x2a2a63ca, 0x00826175), never, {"PlaySound"}, true},      // TT Scaleable Proximity: which fan is heard
};

struct skipped {
    const char *script;   // its name; with a * at the end, how the names of several begin
    bool replay;   // only in the REPLAY tier
};

// The root scripts that are not executed. In SKIP one is here when nothing it writes is read by a script outside this
// list, except by one whose own outputs lead nowhere, and it takes no random number, sends no message, starts no script,
// makes and deletes no object. That exception is Ball_LightningSphere: it asks whether Misc_Lightning still plays, which
// Sound_Manager also stops, and may stay active for longer. REPLAY leaves out everything that only draws or sounds.
// Those looked at and kept: docs/measurements/script-strip.md and script-replay-tier.md.
const skipped kSkipped[] = {
    {"Sound_Manager", false},              // rolling, hits, effects: waits for messages and touches, sets gains, plays
    {"P_Extra_Life Anim Script", false},   // the extra life's sphere swings and glows, its shadow is shown
    {"Music_Manager", true},
    {"Ball_Shadow", true},
    {"Gameplay_Sky", true},                // Gameplay_Events fades its picture
    {"Gameplay_Blitz", true},              // lightning; its message Donner goes to Sound_Manager only
    {"Ball_LightningSphere", true},        // around a new ball; starts the next one
    {"BallParticle_Frame script", true},
    {"P_Extra_Life_Particle_Blob Script", true},
    {"P_Extra_Life_Particle_Fizz Script", true},
    {"P_Extra_Point_Ball_HitFrame*", true},
    {"P_Extra_Point_Frame*", true},
    {"P_Modul_18_Particle Script", true},
    {"PC_TwoFlames_CenterFlame script", true},
    {"PC_TwoFlames_SmallFlame*", true},
    {"PS_FourFlames_Flame_*", true},
};

bool matches(const char *name, const char *pattern) {
    const size_t length = std::strlen(pattern);
    if (pattern[length - 1] == '*') return !std::strncmp(name, pattern, length - 1);
    return !std::strcmp(name, pattern);
}

const CKGUID kManager(0x5be3a1c7, 0x2f904d68);

class manager : public CKBaseManager {
public:
    manager(CKContext *context, tier wanted)
        : CKBaseManager(context, kManager, const_cast<CKSTRING>("Unwatched Blocks")), tier_(wanted) {
        context->RegisterNewManager(this);
    }
    CKDWORD GetValidFunctionsMask() override { return CKMANAGER_FUNC_PostLoad; }

    // Every file loaded ends here, after the blocks' own load callbacks; loading sets a block's function anew.
    // Only what was made since the last file is looked at: CK lists objects in the order they were made in, and gives
    // each a higher lifetime than all before it.
    CKERROR PostLoad() override {
        std::vector<CKObjectHandle> look = std::exchange(ask_again_, {});
        const CK_ID *blocks = m_Context->GetObjectsListByClassID(CKCID_BEHAVIOR);
        const int count = m_Context->GetObjectsCountByClassID(CKCID_BEHAVIOR);
        const CKQWORD before = newest_;
        for (int i = count - 1; i >= 0; --i) {
            const CKObjectHandle block = m_Context->GetObjectHandle(blocks[i]);
            if (block.Lifetime <= before) break;
            newest_ = std::max(newest_, block.Lifetime);
            look.push_back(block);
        }
        for (const CKObjectHandle &handle : look) {
            auto *block = static_cast<CKBehavior *>(m_Context->GetObjectByHandle(handle));
            if (!block) continue;   // one of ask_again_, deleted since
            if (const row *r = row_of(block)) {
                if (r->only && !r->only(block)) ask_again_.push_back(handle);
                else if (block->GetFunction() != stand_in(*r)) block->SetFunction(stand_in(*r));
            }
            if (tier_ >= SKIP && is_skipped(block)) block->ModifyFlags(CKBEHAVIOR_SKIPPED, 0);
        }
        return CK_OK;
    }

    // The number of blocks whose function is not the stand-in.
    int missed() {
        int found = 0;
        const XObjectPointerArray &blocks = m_Context->GetObjectListByType(CKCID_BEHAVIOR, TRUE);
        for (int i = 0; i < blocks.Size(); ++i) {
            auto *block = static_cast<CKBehavior *>(blocks[i]);
            const row *r = row_of(block);
            found += r && (!r->only || r->only(block)) && block->GetFunction() != stand_in(*r);
        }
        return found;
    }

private:
    bool is_skipped(CKBehavior *script) const {
        if (script->GetType() != CKBEHAVIORTYPE_SCRIPT || !script->GetName()) return false;
        for (const skipped &s : kSkipped)
            if ((tier_ == REPLAY || !s.replay) && matches(script->GetName(), s.script)) return true;
        return false;
    }

    // The block's row; its `only` is not asked here. Null: none.
    const row *row_of(CKBehavior *block) const {
        if (!block->IsUsingFunction()) return nullptr;
        const CKGUID guid = block->GetPrototypeGuid();
        for (const row &r : kTable)
            if (guid == r.block && (!r.replay || tier_ == REPLAY) && (!r.graphs[0] || inside(block, r))) return &r;
        return nullptr;
    }
    static CKBEHAVIORFCT stand_in(const row &r) {
        return r.stand_in ? r.stand_in : CKGetPrototypeFromGuid(kNop)->GetFunction();
    }
    static bool inside(CKBehavior *block, const row &r) {
        for (CKBehavior *graph = block->GetParent(); graph; graph = graph->GetParent())
            for (const char *wanted : r.graphs)
                if (wanted && graph->GetName() && !std::strcmp(graph->GetName(), wanted)) return true;
        return false;
    }

    tier tier_;
    CKQWORD newest_ = 0;   // the lifetime of the last block looked at
    std::vector<CKObjectHandle> ask_again_;   // blocks their row's `only` has said no to: a script may give them another target
};

manager *of(CKContext *context) { return static_cast<manager *>(context->GetManagerByGuid(kManager)); }

}  // namespace

void install(CKContext *context, tier wanted) {
    if (of(context)) return;
    auto *particles = ParticleManager::GetManager(context);
    particles->SetUnseen(TRUE, wanted == DRAWS);
    // Their bounds decide which score balls the view update turns toward the camera.
    particles->SetKeepSpriteBounds(wanted != REPLAY);
    if (auto *fonts = static_cast<CKFontManager *>(context->GetManagerByGuid(FONT_MANAGER_GUID))) fonts->SetMousePickingEnabled(wanted < SKIP);
    context->SetLoadBitmapData(wanted != REPLAY);
    context->SetLoadSoundData(wanted != REPLAY);
    new manager(context, wanted);   // the context's from here on
}

int missed(CKContext *context) { return of(context) ? of(context)->missed() : 0; }

}  // namespace unwatched
