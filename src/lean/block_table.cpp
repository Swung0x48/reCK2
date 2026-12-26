// The block table (docs/spec/block-table.md). Every row was read in the
// source its comment or its kernel names, at the pinned BuildingBlocks commit.
//
// Local rows: the comment names the CK calls the function makes, so that a
// reader can check that it touches only the block's own part of the graph
// state: no other behaviour's state, no program edit, no script activated,
// reset or executed. What it does to the world is in reads and writes.
// Operations a call reaches count by the operation table (signatures.cpp).

#include "reck2/lean/block_table.hpp"

#include <algorithm>
#include <iterator>
#include <string_view>

#include "reck2/lean/kernel_call.hpp"

namespace reck2::lean {

namespace {

using namespace world;
using namespace block;

constexpr Opens First = Opens::always(1);              // output 0 and no other
constexpr Opens FirstTwo = Opens::always(3);           // output 0 or 1
constexpr Opens AnyOutput = Opens::always(Opens::Any);  // not read closely, or indeed any
constexpr std::uint32_t Any = Opens::Any, Own = Opens::Own;

// Parameter types, CKPGUID_.
constexpr program::Guid Float = {0x47884c3f, 0x432c2c20}, Entity3d = {0x5b8a05d5, 0x31ea28d4}, NoType = {0x1cb10760, 0x419f50c5};

constexpr const char* InterpolatorFunctions[] = {
    "InterpolatorVector", "Interpolator2DVector", "InterpolatorInt",        "InterpolatorColor",
    "ColorHSVInterpolator", "InterpolatorMatrix", "InterpolatorQuaternion", "InterpolatorRectangle"};
constexpr const char* BezierFunctions[] = {"BezierProgression", "BezierProgressionTimeBasedOld"};
constexpr const char* LinearFunctions[] = {"LinearProgression", "LinearProgressionTimeBasedOld"};
constexpr const char* StreamingFunctions[] = {"StreamingEventV1"};
constexpr const char* CounterFunctions[] = {"Counter"};

constexpr BlockRow Table[] = {
    // --- Local, small: the kernels.

    // ActivateInput and ActivateOutput of every port.
    {"Nop", {0x302561c4, 0x0d282980}, 0x00010000, 0, 0, Wait::None, AnyOutput, Local, "Logics/Behaviors/Nop.cpp"},
    // ActivateInput(0), GetInputParameterValue(0), ActivateOutput 0 or 1.
    {"Binary Switch", {0xeb506901, 0x984afccc}, 0x00010000, 0, 0, Wait::None, FirstTwo, Local, "Logics/Behaviors/BinarySwitch.cpp", {}, {"BinarySwitch"}},
    // ActivateInput(0, FALSE), GetInputParameterValue(0), GetInputParameter 1
    // and 2 with GetGUID, GetReadDataPtr and GetValue, the parameter
    // manager's IsDerivedFrom, ActivateOutput 0 or 1.
    {"Test", {0x17d66d26, 0x726b7dec}, 0x00010000, 0, 0, Wait::None, FirstTwo, Local, "Logics/Behaviors/Test.cpp", {}, {"Test", "CreateTestProto"}},
    // DoOpera: GetInputParameter 0 and 1, GetOutputParameter(0),
    // GetLocalParameterReadDataPtr(0) (the operation function its load
    // callback stored), that function on the three parameters, DataChanged of
    // the output, ActivateInput(0, FALSE), ActivateOutput(0). What it reads,
    // writes and draws is the operation's: some call rand(), some read
    // entities, arrays or groups, adding to an object array changes it.
    {"Op", {0x2d5d6d01, 0x6a353eb0}, 0x00020000, Unread, Unread, Wait::None, First, Local | RunsOp | Random, "Logics/Behaviors/DoOp.cpp", {}, {"DoOpera"}},
    // Port 0, the real sources and values of the inputs, GetWriteDataPtr and
    // DataChanged of the outputs, the context's DeltaTime.
    {"Per Second", {0x448e54ce, 0x75a655c5}, 0x00010000, 0, 0, Wait::None, First, Local, "Logics/Behaviors/PerSecond.cpp"},
    // GetInputParameterValue, SetOutputParameterValue, port 0.
    {"Identity", {0x15151652, 0xaeefffd5}, 0x00010000, 0, 0, Wait::None, First, Local, "Logics/Behaviors/Identity.cpp"},
    // TimerMini: ports 0, input parameter 0, output parameter 0 (the time so
    // far), DeltaTime.
    {"Delayer", {0x15d472a5, 0x3bea409f}, 0x00020000, 0, 0, Wait::Time, First, Local, "Logics/Behaviors/TimerMini.cpp"},
    // InterpolatorFloat, or the function of the output's type: port 0, input
    // parameters 0 to 2, output parameter 0.
    {"Interpolator", {0x35503950, 0x2dde7a65}, 0x00010000, 0, 0, Wait::None, First, Local | NeedsSources, "Logics/Behaviors/Interpolator.cpp", InterpolatorFunctions},
    // BezierProgressionTimeBased: ports, input parameters 0 to 3 (the last a
    // curve, CK2dCurve::GetY), output parameters 0 to 3, DeltaTime.
    {"Bezier Progression", {0x6bb8699a, 0x29fb6a4b}, 0x00010005, 0, 0, Wait::None, FirstTwo, Local | NeedsSources, "Logics/Behaviors/BezierProgression.cpp", BezierFunctions},
    // LinearProgressionTimeBased: as above, without the curve.
    {"Linear Progression", {0xfff45680, 0xaa512a39}, 0x00010005, 0, 0, Wait::None, FirstTwo, Local | NeedsSources, "Logics/Behaviors/LinearProgression.cpp", LinearFunctions},
    // StreamingEventV2: every port, local parameter 0, output parameter 0.
    {"Streaming Event", {0x1f0b52bf, 0x4c3342dd}, 0x00020000, 0, 0, Wait::None, {0, {Own, Own, Own, Own}}, Local, "Logics/Behaviors/StreamingEvent.cpp", StreamingFunctions, {"StreamingEventV2"}},
    // ArrayGetElement: GetTarget (reads the target parameter's real source
    // with update), GetInputParameterValue 0 and 1, the array's GetElement and
    // GetColumnType, GetOutputParameter(0) with GetGUID, GetParameterClassID,
    // SetValue or CopyValue from a parameter the array holds,
    // CKContext::GetObject, CKIsChildClassOf, port 0, ActivateOutput 0 or 1.
    {"Get Cell", {0x33b99f51, 0x07d95c45}, 0x00010000, Array, 0, Wait::None, FirstTwo, Local, "Logics/Behaviors/ArrayGetElement.cpp", {}, {"ArrayGetElement", nullptr, {}, nullptr, false, true}},
    // ArraySetElement: GetTarget, GetInputParameterValue 0 and 1,
    // GetInputParameter(2)->GetRealSource, the array's
    // SetElementValueFromParameter, port 0, ActivateOutput 0 or 1.
    {"Set Cell", {0x30ed1c6d, 0x4a3b7067}, 0x00010000, Array, Array, Wait::None, FirstTwo, Local, "Logics/Behaviors/ArraySetElement.cpp"},
    // CounterV2: ports, input parameters 0 to 2, GetWriteDataPtr and
    // DataChanged of output parameter 0.
    {"Counter", {0x998f000f, 0xf000f899}, 0x00020000, 0, 0, Wait::None, FirstTwo, Local, "Logics/Behaviors/Counter.cpp", CounterFunctions},
    // Sequencer2: ports 0 and 1, GetOutputCount, output parameter 0 (the
    // place), ActivateOutput(place + 1).
    {"Sequencer", {0x42530844, 0x257b6053}, 0x00020000, 0, 0, Wait::None, {0, {1, Any, 0, 0}}, Local, "Logics/Behaviors/sequencer.cpp"},
    // Ports, GetInputParameterObject(0), the group's GetObjectCount and
    // GetObject, output parameters 0 and 1 or local parameter 0 (the place).
    {"Group Iterator", {0x6050252f, 0x3aa82d40}, 0x00010000, Group, 0, Wait::None, FirstTwo, Local, "Logics/Behaviors/GroupIterator.cpp", {}, {"GroupIterator"}},
    // GetOwner, GetInputParameterCount, ports, the owner's
    // GetLastFrameMessageCount and GetLastFrameMessage, GetMsgType,
    // GetInputParameterValue(i), ActivateOutput(i).
    {"Switch On Message", {0x1bb23f1d, 0x17ff14b9}, 0x00010000, Message, 0, Wait::Message, {Any, {Any, 0, Any, Any}}, Local | NeedsSources, "Logics/Behaviors/SwitchOnMessage.cpp", {}, {"SwitchOnMessage"}},
    // GetTarget, input parameter 0, ports 0 and 1, the message manager's
    // RegisterWait and UnRegisterWait for output 0, which set and clear
    // CKBEHAVIOR_WAITSFORMESSAGE.
    {"Wait Message", {0x4587ffee, 0x4587ffdd}, 0x00010000, Message, Message, Wait::Called, Opens::always(0), Local, "Logics/Behaviors/WaitMes.cpp"},
    // Ports, GetManagerByGuid(INPUT_MANAGER_GUID) and IsKeyDown, the input
    // parameters, output parameter 0 (whether they were down).
    {"Key Event", {0x1af2274b, 0x6b8c1524}, 0x00010000, Input, 0, Wait::Key, {3, {3, 0, 3, 3}}, Local, "Controllers/Behaviors/KeyEvent.cpp", {}, {"KeyEvent", nullptr, {0xf787c904, 0x00000000}}},
    // The TT TimeManager (TimeManager.h: Reset, Pause, Play, Now, Elapse write
    // its own two fields), ports 0 to 3, DeltaTime, SetOutputParameterValue(0).
    {"TT_Timer", {0x6ac67901, 0x7d2a6059}, 0x00010000, Manager, Manager, Wait::Always, {0, {Own, Own, Own, Own}}, Local, "TT_Toolbox_RT/Behaviors/Timer.cpp", {}, {"Timer", nullptr, {0x60632e28, 0x7d3b3c7d}, "TimeManager"}},
    // Ports, input parameters 0 to 7, local parameters 0 to 4, output
    // parameters 0 and 1, two entities' GetPosition or GetBaryCenter. Most
    // calls are the countdown in local parameter 1.
    {"TT Scaleable Proximity", {0x2a2a63ca, 0x00826175}, 0x00010000, Entity, 0, Wait::Countdown, {15, {15, 0, 15, 15}}, Local | NeedsSources, "TT_Toolbox_RT/Behaviors/ScaleableProximity.cpp", {}, {"ScaleableProximity"}, 1},
    // GetTarget, port 0, input parameters 0 to 3, CK3dEntity::Rotate.
    {"Rotate", {0xffffffee, 0xeeffffff}, 0x00010000, Entity, Entity, Wait::None, First, Local, "3DTrans/Behaviors/Rotate.cpp"},
    // GetTarget, ports, input parameters 0 to 2, the sound's SetLoopMode,
    // Play, Stop, Pause, Resume, IsPlaying.
    {"Wave Player", {0x5bde0e45, 0x2e2107d5}, 0x00010000, Sound, Sound, Wait::Sound, {2, {1, 2, 6, 2}}, Local, "Sounds/Behaviors/WavePlay.cpp"},
    // GetTarget, port 0, input parameter 0, the sound's SetGain.
    {"Volume Control", {0x33613f21, 0x776b185b}, 0x00010000, 0, Sound, Wait::None, First, Local | Display, "Sounds/Behaviors/VolumeControl.cpp"},
    // GetTarget, port 0, input parameter 0, the sound's SetPitch. Not Display:
    // the pitch decides when the sound is over, which Wave Player tells.
    {"Pitch Control", {0x7b7c731e, 0x175b27a3}, 0x00010000, 0, Sound, Wait::None, First, Local | NeedsSources, "Sounds/Behaviors/FrequencyControl.cpp"},
    // GetTarget, port 0, input parameters 0 and 1, GetVersion, the material's
    // GetDiffuse, SetDiffuse and blend modes.
    {"Set Diffuse", {0xe1e1e1e1, 0x1e1e1e1e}, 0x00020000, Material, Material, Wait::None, First, Local | Display | NeedsSources, "Materials-Textures/Behaviors/SetDiffuse.cpp"},
    // GetTarget, port 0, local parameters 0 to 2, input parameters 0 and 1,
    // output parameters 0 and 1, the entity's GetPosition, DeltaTime.
    {"TT SpeedOMeter", {0x51bd5521, 0x672c67bf}, 0x00010000, Entity, 0, Wait::None, First, Local, "TT_Gravity_RT/Behaviors/SpeedOMeter.cpp"},
    // Ports, local parameter 0, input parameters 0 to 4, GetPosition, SetGain.
    {"TT ProximityVolumeControl", {0x38571b61, 0x64cd2174}, 0x00010000, Entity, Sound, Wait::Always, {2, {1, 2, 2, 2}}, Local | Display | NeedsSources, "TT_Gravity_RT/Behaviors/ProximityVolumeControl.cpp"},
    // Ports, input parameter 0, output parameters 0 (the time so far) and 1,
    // DeltaTime. The graph loops it by a link of one frame.
    {"Timer", {0xa2a5a63a, 0xe4e7e8e5}, 0x00010005, 0, 0, Wait::None, FirstTwo, Local, "Logics/Behaviors/TimeTimer.cpp"},
    // Port 0, GetTarget, input parameters 0 to 2, CK3dEntity::SetPosition.
    {"Set Position", {0xe456e78a, 0x456789aa}, 0x00010000, Entity, Entity, Wait::None, First, Local, "3DTrans/Behaviors/SetPosition.cpp"},

    // --- Local, called through CK.

    // Interface/Behaviors/Text2D.cpp, Text2D: GetTarget, ports 0 and 1,
    // GetLocalParameterValue(0), the 2D entity's AddPostRenderCallBack; with
    // the Multiple option it calls Text2DRenderCallback itself, whose Multiple
    // branch reads its input parameters (GetInputParameterValue,
    // GetInputParameterReadDataPtr, GetInputParameterObject), GetVersion,
    // CKGetObject and draws through the font manager and the render context.
    // The other branch writes output parameters 0 and 1, but only from the
    // render callback, outside Execute.
    {"2D Text", {0x055b29fe, 0x662d5ca0}, 0x00020000, Entity | Manager, Entity, Wait::Always, {0, {1, 2, 0, 0}}, Local, nullptr},

    // --- Large, or with a hold on more than its own part: called through CK,
    // but for those that name a kernel.

    // TT_ParticleSystems_RT/GeneralParticleSystem.cpp: an emitter in the heap.
    {"TT_TimedependentPointParticlesystem", {0x569d2cc2, 0x3bcb01b9}, 0x00010000, Entity | Heap, Entity | Heap, Wait::Always, AnyOutput, Random, nullptr},
    {"PlanarParticleSystem", {0x49957bfe, 0x0ff27ffc}, 0x00010000, Entity | Heap, Entity | Heap, Wait::Always, AnyOutput, Random, nullptr},
    {"Point Particle System", {0x506b40f7, 0x30852e46}, 0x00010000, Entity | Heap, Entity | Heap, Wait::Always, AnyOutput, Random, nullptr},
    // Activates, deactivates and resets the scripts of its small balls and of
    // the frames they leave: not Local, so a kernel but no kcall. The balls are
    // in the heap, behind local parameter 1. Input 1 switches it off and input
    // 2 sets it up, neither opens anything. Inputs into variables it has not set.
    // The interface manager's switch says x87 formulas or float ones.
    {"TT Extra", {0x36106bd9, 0x51813906}, 0x00010000, Entity | Group | Manager | Heap | Script, Entity | Heap | Script, Wait::Always, {7, {7, 0, 0, 0}}, NeedsSources, "TT_Gravity_RT/Behaviors/Extra.cpp", {}, {"Extra", nullptr, {0x30833801, 0x6dee620d}, "InterfaceManager", true}},
    // TT_Gravity_RT/Behaviors/Sky.cpp: switched on, it makes its mesh and entity.
    {"TT Sky", {0x36691920, 0x3b261630}, 0x00010000, Entity | Material | Heap, Entity | Material | Heap, Wait::Always, AnyOutput, Creates | Display, nullptr},
    // GetTarget, input parameters 0 to 11 (the floats into variables it has not
    // set), ports 0 and 1, local parameters 0 (switched on) and 1, two entities'
    // GetPosition, the target's SetPosition, DeltaTime, output parameter 0.
    // Output 1 when input 1 is active, or no input while it is switched off.
    {"TT Set Dynamic Position", {0x0fd4755f, 0x7de22dc8}, 0x00010000, Entity, Entity, Wait::Always, {2, {1, 2, 0, 0}}, Local | NeedsSources, "TT_Toolbox_RT/Behaviors/SetDynamicPosition.cpp", {}, {"SetDynamicPosition"}, -1, "SetDynamicPositionOfNoCamera"},
    // Port 0, input parameters 0 to 2, of every member of the group GetObject,
    // CKIsChildClassOf and GetPosition, the referential's Transform, output
    // parameters 0 (first none, then the result) and 1.
    {"Get Nearest In Group", {0x085207eb, 0x584950d8}, 0x00010000, Entity | Group, 0, Wait::None, First, Local, "Logics/Behaviors/GetNearestInGroup.cpp", {}, {"GetNearestInGroup"}},
    // Port 0, GetManagerByGuid, input parameters 0 to 3, the collision manager's
    // BoxBoxIntersection: GetWorldMatrix and GetBoundingBox or GetHierarchicalBox
    // of both entities, which bring the boxes they keep up to date.
    {"Box Box Intersection", {0x64154401, 0x76cf37af}, 0x00010000, Entity, Entity, Wait::None, FirstTwo, Local, "Collision/Behaviors/BoxBoxIntersection.cpp", {}, {"BoxBoxIntersection", nullptr, {0x38244712, 0x00000000}}},
    // Logics/Behaviors/Calculator.cpp: parses the expression; the parsed nodes
    // are in the heap, behind local parameter 1.
    {"Calculator", {0x4bc209b8, 0x5b3679b0}, 0x00020000, Heap, Heap, Wait::None, AnyOutput, 0, nullptr},
    // TT_Gravity_RT/Behaviors/SimpleShadow.cpp: a render callback does the work.
    {"TT Simple Shadow", {0x7f0517c2, 0x52cc76bb}, 0x00010000, Entity, Entity | Material | Heap, Wait::Always, AnyOutput, Creates | Display, nullptr},
    // TT_Gravity_RT/Behaviors/TextureSine.cpp: a loop over the mesh's vertices.
    {"TT_TextureSine", {0x009c1208, 0x3a8d779e}, 0x00010000, Material, Material, Wait::None, AnyOutput, Display, nullptr},
    // physics_RT/Behaviors: objects of the physics engine.
    {"Physicalize", {0x7522370e, 0x37ec15ec}, 0x00010000, Entity | Physics, Physics, Wait::None, AnyOutput, 0, nullptr},
    {"PhysicsCollDetection", {0x7435488d, 0x201d1188}, 0x00010001, Physics | Heap, Physics | Heap, Wait::Always, AnyOutput, 0, nullptr},
    {"PhysicsContinuousContact", {0x199e4cf1, 0x545a78fe}, 0x00010001, Physics | Heap, Physics | Heap, Wait::Always, AnyOutput, 0, nullptr},
    {"SetPhysicsForce", {0x56e20c57, 0x0b926068}, 0x00010000, Entity | Physics | Heap, Physics | Heap, Wait::None, AnyOutput, 0, nullptr},
    // Narratives/Behaviors: files, copies. Sound Load runs on until its thread
    // has the sound.
    {"Object Load", {0x7bd977d7, 0x26396c0c}, 0x00010000, Unread, Unread, Wait::None, AnyOutput, Creates, nullptr},
    {"Sound Load", {0x02bc537c, 0x147c22e0}, 0x00010000, Unread, Unread, Wait::Always, AnyOutput, Creates, nullptr},
    {"Object Copy", {0x3f6b0ac7, 0x47d20f78}, 0x00020000, Unread, Unread, Wait::None, AnyOutput, Creates, nullptr},
};

// Each reads its arguments through ReadFloat or ReadObjectID, writes the result once and reaches nothing else.
constexpr OperationRow Operations[] = {
    {"CKFloatSubtractFloatFloat", {0x67641171, 0x6499077a}, Float, Float, Float},
    {"CKFloatGetY3dentity", {0x389f72bd, 0x7aef3482}, Float, Entity3d, NoType},
};

}  // namespace

std::span<const OperationRow> operation_table() {
    return Operations;
}

std::span<const BlockRow> block_table() {
    return Table;
}

const BlockRow* block_row(program::Guid guid, std::uint32_t version) {
    const auto row = std::find_if(std::begin(Table), std::end(Table),
                                  [&](const BlockRow& r) { return r.guid == guid && r.version == version; });
    return row == std::end(Table) ? nullptr : row;
}

bool holds_for(const BlockRow& row, const char* function) {
    return !function || (row.stand_in && std::string_view(row.stand_in) == function) ||
           std::any_of(row.also.begin(), row.also.end(), [&](const char* name) { return std::string_view(name) == function; });
}

bool called_by_kernel(const BlockRow& row, std::size_t outputs) {
    return row.kernel && row.is(block::Local) && row.wait != Wait::Called && outputs <= KernelOutputs;
}

std::uint64_t outputs_from(const BlockRow& row, std::uint64_t active) {
    const auto wide = [](std::uint32_t outputs) { return outputs == Opens::Any ? ~std::uint64_t{0} : outputs; };
    if (active == 0)
        return wide(row.opens.idle);
    std::uint64_t outputs = 0;
    for (int i = 0; i < 64; ++i)
        if (active >> i & 1) {
            const std::uint32_t opens = row.opens.in[std::min(i, 3)];
            outputs |= opens == Opens::Own ? std::uint64_t{1} << i : wide(opens);
        }
    return outputs;
}

}  // namespace reck2::lean
