#include "host_needs.h"

#include <algorithm>
#include <iterator>
#include <utility>
#include <variant>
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

namespace host_needs {
namespace {

using reck2::blocks::Change;
using reck2::blocks::Changes;
using reck2::blocks::LeaveOut;
using reck2::blocks::StandIn;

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

bool text_shown(const CKBehaviorContext &) { return true; }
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

// What a row leaves out: what one kind of block does,
struct block {
    const char *name;
    CKGUID kind;
    const char *by;            // the name of what stands in,
    CKBEHAVIORFCT function;    // and that; null: the function of Virtools' own Nop
    const char *graphs[2] = {};   // as StandIn has them (reck2/blocks/changes.hpp)
    bool (*only)(CKBehavior *) = nullptr;
};
// a root script,
using script = LeaveOut;
// or work of the engine itself. Only this is done to the context; the others are passes of the table of changes.
struct work {
    void (*leave_out)(CKContext *);
};

struct saving {
    unsigned kept_for;   // done as long as the host has one of these needs
    std::variant<block, script, work> what;
};

// Every row was checked in the source of the block or script: what it writes, and that nothing reads it but drawing, sound
// or another row that the same needs keep. Two exceptions: TT_TextureSine's stand-in fires its output and the original
// would not with a mesh that has no texture coordinates; and Ball_LightningSphere may stay active for longer, as it asks
// whether a sound still plays that Sound_Manager stops, but its outputs lead nowhere. Blocks and scripts looked at and kept:
// hosts/README.md, docs/measurements/script-strip.md and script-replay-tier.md.
// Scripts are known by their names: a map that gives one of these to a script the ball needs must not be played without
// the needs of its row.
const saving kTable[] = {
    // Sound. Gain, pitch and pan are read back only by TT_GetSoundProperties, which feeds these three blocks.
    {SOUND, block{"Volume Control", CKGUID(0x33613f21, 0x776b185b), "nop", nullptr}},
    {SOUND, block{"Pitch Control", CKGUID(0x7b7c731e, 0x175b27a3), "nop", nullptr}},
    {SOUND, block{"Panning Control", CKGUID(0x6a5f17af, 0x63480864), "nop", nullptr}},
    {SOUND, block{"Play Sound Instance", CKGUID(0x00283a35, 0x38ef6b48), "nop", nullptr}},   // a sound source, no CK object
    {SOUND, block{"TT ProximityVolumeControl", CKGUID(0x38571b61, 0x64cd2174), "when-triggered", work_when_triggered<proximity>}},   // a gain every frame
    {SOUND, block{"TT Scaleable Proximity", CKGUID(0x2a2a63ca, 0x00826175), "never", never, {"PlaySound"}}},   // which fan is heard
    {SOUND, script{"Sound_Manager"}},      // rolling, hits, effects: waits for messages and touches, sets gains, plays
    {SOUND, work{[](CKContext *context) { context->SetNoSounds(TRUE); }}},   // the contents of sound files

    // Colours, textures, texture coordinates, lights: written, never read by a script.
    {PICTURE, block{"Set Emissive", CKGUID(0xd1d1d1d1, 0x30303030), "nop", nullptr}},
    {PICTURE, block{"Set Diffuse", CKGUID(0xe1e1e1e1, 0x1e1e1e1e), "nop-on-target", nop_on_target}},
    {PICTURE, block{"Set Texture", CKGUID(0xeb123eb5, 0x5be321be), "nop", nullptr}},
    {PICTURE, block{"Texture Scroller", CKGUID(0xf11d010a, 0xfb1d010a), "nop", nullptr}},
    {PICTURE, block{"TT_TextureSine", CKGUID(0x009c1208, 0x3a8d779e), "nop-on-target", nop_on_target}},   // its own clock stops too
    {PICTURE, block{"Set Light Color", CKGUID(0x32115590, 0x78951230), "nop-on-target", nop_on_target}},

    // Poses. Other scripts move bodies and reference frames with these blocks: only where the object is a picture, the
    // fan's rotor and the lightning sphere. No other block names them, only Show and Hide.
    {PICTURE, block{"Rotate", CKGUID(0xffffffee, 0xeeffffff), "nop-on-target", nop_on_target, {"P_Modul_18_Particle Script", "Ball_LightningSphere"}}},
    {PICTURE, block{"Scale", CKGUID(0x41236987, 0xa54a87a6), "nop-on-target", nop_on_target, {"Ball_LightningSphere"}}},

    // Switched on and off; in the frames between they hand a callback to the renderer or move the sky.
    {PICTURE, block{"2D Text", CKGUID(0x055b29fe, 0x662d5ca0), "when-triggered", work_when_triggered<text_shown>}},
    {PICTURE, block{"TT Simple Shadow", CKGUID(0x7f0517c2, 0x52cc76bb), "when-triggered", work_when_triggered<shadow>}},   // On makes a material
    {PICTURE, block{"TT Sky", CKGUID(0x36691920, 0x3b261630), "when-triggered", work_when_triggered<sky>}},   // On makes a mesh and an entity

    {PICTURE, script{"P_Extra_Life Anim Script"}},   // the extra life's sphere swings and glows, its shadow is shown
    {PICTURE, work{[](CKContext *context) { context->SetNoPictures(TRUE); }}},   // the contents of picture files
    // No graphics card draws the meshes: their triangles are not put in the order its cache likes best.
    {PICTURE, work{[](CKContext *context) { context->GetRenderManager()->SetRenderOptions(const_cast<CKSTRING>("VertexCache"), 0); }}},
    // Of a particle only what is left of its life is kept. It is born, ages and dies with the same random draws, so every
    // particle block ends in the same frame.
    {PICTURE, work{[](CKContext *context) { ParticleManager::GetManager(context)->SetUnseen(TRUE, TRUE); }}},
    // What is under the mouse. Only Push Button and Drag'n'Drop ask, and who sees no picture points at nothing.
    {PICTURE, work{[](CKContext *context) {
         if (auto *fonts = static_cast<CKFontManager *>(context->GetManagerByGuid(FONT_MANAGER_GUID))) fonts->SetNoMouse(TRUE);
     }}},

    {CAMERA, block{"TT Set Dynamic Position", CKGUID(0x0fd4755f, 0x7de22dc8), "follows-no-camera", camera_stays, {}, moves_camera}},

    // Whatever draws random numbers. No particles at all, so nothing is left to do for the scripts that only make some.
    {PICTURE | RANDOM, block{"Point Particle System", POINTSYSTEM_GUID, "no-particles", no_particles}},
    {PICTURE | RANDOM, block{"Planar Particle System", PLANARSYSTEM_GUID, "no-particles", no_particles}},
    {PICTURE | RANDOM, block{"Spherical Particle System", SPHERICALSYSTEM_GUID, "no-particles", no_particles}},
    {PICTURE | RANDOM, block{"TimePoint Particle System", TIMEPOINTSYSTEM_GUID, "no-particles", no_particles}},
    {PICTURE | RANDOM, script{"BallParticle_Frame script"}},
    {PICTURE | RANDOM, script{"P_Extra_Life_Particle_Blob Script"}},
    {PICTURE | RANDOM, script{"P_Extra_Life_Particle_Fizz Script"}},
    {PICTURE | RANDOM, script{"P_Extra_Point_Ball_HitFrame*"}},
    {PICTURE | RANDOM, script{"P_Extra_Point_Frame*"}},
    {PICTURE | RANDOM, script{"P_Modul_18_Particle Script"}},
    {PICTURE | RANDOM, script{"PC_TwoFlames_CenterFlame script"}},
    {PICTURE | RANDOM, script{"PC_TwoFlames_SmallFlame*"}},
    {PICTURE | RANDOM, script{"PS_FourFlames_Flame_*"}},
    {SOUND | RANDOM, script{"Music_Manager"}},                    // a number says which track, and how long until the next draw
    {PICTURE | SOUND | RANDOM, script{"Gameplay_Blitz"}},         // lightning; its message Donner goes to Sound_Manager only
    {PICTURE | SOUND | RANDOM, script{"Ball_LightningSphere"}},   // around a new ball; starts BallParticle_Frame

    // These make objects, so without them later ones have other numbers: only for a host that asks for nothing but the result.
    {ALL, script{"Ball_Shadow"}},
    {ALL, script{"Gameplay_Sky"}},   // Gameplay_Events fades its picture
};

// Needs that bring others along.
const struct {
    unsigned need, also;
    const char *because;
} kBrings[] = {
    {PICTURE, CAMERA, "the picture is taken from there"},
    {PICTURE, RANDOM, "it places the particles"},
    {SOUND, CAMERA, "sounds are heard from there"},
    {SOUND, RANDOM, "it chooses the music"},
};

const struct {
    const char *word;
    unsigned needs;
} kNeeds[] = {{"picture", PICTURE}, {"sound", SOUND}, {"camera", CAMERA}, {"random", RANDOM}},
  kNames[] = {
    {"nothing", 0},
    {"client", ALL}, {"timeline", CAMERA | RANDOM}, {"simulation", RANDOM}, {"replay", 0},
};

// Who draws from the shared sequence, beside particles: two blocks, and a parameter operation.
const CKGUID kRandom(0x0c622386, 0x1c3054f7), kRandomSwitch(0x79d72fde, 0x2e9d0912), kRandomOperation(0x3dcb6039, 0x7b744e45);

// Scripts that draw and that a host without RANDOM may run all the same.
const script kDrawsAllowed[] = {
    {"Ball_Explosion_*"},   // where the pieces fly. BallanceMMO gives these blocks a generator of its own in every world
    {"MenuLevel_Init"},     // what stands behind the menu
};

const char *name_of(CKObject *object) { return object->GetName() ? object->GetName() : ""; }

CKBehavior *root_of(CKBehavior *graph) {
    while (CKBehavior *parent = graph->GetParent()) graph = parent;
    return graph;
}

const CKGUID kManager(0x5be3a1c7, 0x2f904d68);

// Without RANDOM: says after every file which of its scripts draw random numbers.
class manager : public CKBaseManager {
public:
    manager(CKContext *context, std::vector<LeaveOut> left_out, Say say)
        : CKBaseManager(context, kManager, const_cast<CKSTRING>("Host Needs")), left_out_(std::move(left_out)), say_(std::move(say)) {
        context->RegisterNewManager(this);
    }
    CKDWORD GetValidFunctionsMask() override { return CKMANAGER_FUNC_PostLoad; }

    CKERROR PostLoad() override {
        const std::vector<CKObject *> behaviors = made_since(CKCID_BEHAVIOR), operations = made_since(CKCID_PARAMETEROPERATION);
        newest_ = std::max(youngest(behaviors), youngest(operations));
        say_who_draws(behaviors, operations);
        return CK_OK;
    }

private:
    CKQWORD age(CKObject *object) const { return m_Context->GetObjectHandle(object->GetID()).Lifetime; }

    // The objects of a class that the last file made, the newest first: CK lists objects in the order they were made in,
    // and gives each a higher lifetime than all before it.
    std::vector<CKObject *> made_since(CK_CLASSID type) const {
        std::vector<CKObject *> made;
        const CK_ID *all = m_Context->GetObjectsListByClassID(type);
        for (int i = m_Context->GetObjectsCountByClassID(type) - 1; i >= 0; --i) {
            CKObject *object = m_Context->GetObject(all[i]);
            if (age(object) <= newest_) break;
            made.push_back(object);
        }
        return made;
    }
    CKQWORD youngest(const std::vector<CKObject *> &made) const { return made.empty() ? newest_ : age(made.front()); }

    void say_who_draws(const std::vector<CKObject *> &behaviors, const std::vector<CKObject *> &operations) const {
        std::vector<CKBehavior *> said;
        const auto draws = [&](CKBehavior *graph) {
            CKBehavior *root = root_of(graph);
            for (const script &s : kDrawsAllowed)
                if (s.is(name_of(root))) return;
            if (is_left_out(root) || std::find(said.begin(), said.end(), root) != said.end()) return;
            said.push_back(root);
            say_(std::string("the script \"") + name_of(root) + "\" draws random numbers, and the host does not need the shared "
                 "sequence: they are not the ones of the real game");
        };
        for (CKObject *object : behaviors) {
            auto *behavior = static_cast<CKBehavior *>(object);
            if (const CKGUID kind = behavior->GetPrototypeGuid(); kind == kRandom || kind == kRandomSwitch) draws(behavior);
        }
        for (CKObject *object : operations) {
            auto *operation = static_cast<CKParameterOperation *>(object);
            if (operation->GetOperationGuid() == kRandomOperation && operation->GetOwner()) draws(operation->GetOwner());
        }
    }

    bool is_left_out(CKBehavior *root) const {
        return std::any_of(left_out_.begin(), left_out_.end(), [&](const LeaveOut &out) { return out.is(name_of(root)); });
    }

    std::vector<LeaveOut> left_out_;
    Say say_;
    CKQWORD newest_ = 0;   // the lifetime of the newest object looked at
};

Change pass(const block &b) {
    std::string how = b.by;
    for (const char *graph : b.graphs)
        if (graph) how += std::string(" in ") + graph;
    return {b.name, how, StandIn{b.kind, b.function ? b.function : CKGetPrototypeFromGuid(kNop)->GetFunction(), {b.graphs[0], b.graphs[1]}, b.only}};
}
Change pass(const script &s) { return {s.script, "left-out", s}; }

manager *of(CKContext *context) { return static_cast<manager *>(context->GetManagerByGuid(kManager)); }

}  // namespace

void loaded(CKContext *context) {
    if (manager *const m = of(context)) m->PostLoad();
}

std::optional<unsigned> read(const std::string &text) {
    for (const auto &name : kNames)
        if (text == name.word) return name.needs;
    unsigned needs = 0;
    for (size_t at = 0; at <= text.size();) {
        const size_t end = std::min(text.find('+', at), text.size());
        const std::string word = text.substr(at, end - at);
        const auto *row = std::find_if(std::begin(kNeeds), std::end(kNeeds), [&](const auto &n) { return word == n.word; });
        if (row == std::end(kNeeds)) return std::nullopt;
        needs |= row->needs;
        at = end + 1;
    }
    return needs;
}

std::string text(unsigned needs) {
    std::string words;
    for (const auto &row : kNeeds)
        if (needs & row.needs) words += (words.empty() ? "" : "+") + std::string(row.word);
    return words.empty() ? "nothing" : words;
}

unsigned complete(unsigned needs, const Say &say) {
    for (const auto &row : kBrings)
        if (needs & row.need && !(needs & row.also)) {
            needs |= row.also;
            say("the need " + text(row.need) + " brings " + text(row.also) + " along: " + row.because);
        }
    return needs;
}

void declare(CKContext *context, unsigned needs, Changes &changes, Say say) {
    std::vector<LeaveOut> left_out;
    for (const saving &row : kTable) {
        if (needs & row.kept_for) continue;
        if (const auto *b = std::get_if<block>(&row.what)) changes.add(pass(*b));
        else if (const auto *s = std::get_if<script>(&row.what)) left_out.push_back(*s), changes.add(pass(*s));
        else std::get<work>(row.what).leave_out(context);
    }
    if (!(needs & RANDOM)) new manager(context, std::move(left_out), std::move(say));   // the context's from here on
}

}  // namespace host_needs
