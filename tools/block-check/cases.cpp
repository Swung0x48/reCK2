#include "cases.hpp"

#include <algorithm>
#include <iterator>

#include "CKAll.h"
#include "ParameterOperationTypes.h"

namespace block_check {

namespace {

// Types for the block's first output, which chooses the function installed.
void prepare_interpolator(World& world, Random& random) {
    const CKGUID types[] = {CKPGUID_FLOAT, CKPGUID_VECTOR, CKPGUID_2DVECTOR,   CKPGUID_INT, CKPGUID_COLOR,
                            CKPGUID_COLOR, CKPGUID_MATRIX, CKPGUID_QUATERNION, CKPGUID_RECT};
    CKBehavior* block = world.block();
    block->GetOutputParameter(0)->SetGUID(types[random.below(static_cast<int>(std::size(types)))]);
    CKBOOL hsv = random.below(2);
    block->SetLocalParameterValue(0, &hsv);
    block->CallCallbackFunction(CKM_BEHAVIOREDITED);
}

// Any two inputs' types, comparable or not.
void prepare_test(World& world, Random& random) {
    const CKGUID types[] = {CKPGUID_FLOAT, CKPGUID_INT, CKPGUID_BOOL, CKPGUID_STRING, CKPGUID_3DENTITY, CKPGUID_ANGLE};
    CKBehavior* block = world.block();
    const CKGUID a = types[random.below(static_cast<int>(std::size(types)))];
    block->GetInputParameter(1)->SetGUID(a);
    block->GetInputParameter(2)->SetGUID(random.chance(80) ? a : types[random.below(static_cast<int>(std::size(types)))]);
}

// Now and then an output too few: the function throws, and CK goes on.
void prepare_identity(World& world, Random& random) {
    CKBehavior* block = world.block();
    block->CallCallbackFunction(CKM_BEHAVIOREDITED);
    if (random.chance(15))
        CKDestroyObject(block->RemoveOutputParameter(0));
}

// One of the operations CK2 knows, with its own types, in either order.
void prepare_op(World& world, Random& random) {
    CKParameterManager* types = world.context()->GetParameterManager();
    CKBehavior* block = world.block();
    for (int tries = 0; tries < 50; ++tries) {
        const CKOperationType op = random.below(types->GetParameterOperationCount());
        const int count = types->GetAvailableOperationsDesc(types->OperationCodeToGuid(op), nullptr, nullptr, nullptr, nullptr);
        if (count <= 0)
            continue;
        std::vector<CKOperationDesc> known(static_cast<std::size_t>(count));
        types->GetAvailableOperationsDesc(types->OperationCodeToGuid(op), nullptr, nullptr, nullptr, known.data());
        const CKOperationDesc& one = known[static_cast<std::size_t>(random.below(count))];
        if (one.OpGuid == CKOGUID_CONTAIN_STRING)
            continue;  // its Boolean is the address of the match
        if (one.OpGuid == CKOGUID_GET_MATERIAL || one.OpGuid == CKOGUID_GET_MATERIAL_LIST)
            continue;  // a mesh's come in another order from run to run, by CK too
        const bool swap = random.chance(30);
        block->GetInputParameter(0)->SetGUID(swap ? one.P2Guid : one.P1Guid);
        block->GetInputParameter(1)->SetGUID(swap ? one.P1Guid : one.P2Guid);
        block->GetOutputParameter(0)->SetGUID(one.ResGuid);
        block->SetLocalParameterValue(1, &one.OpGuid.d1);
        block->SetLocalParameterValue(2, &one.OpGuid.d2);
        block->CallCallbackFunction(CKM_BEHAVIORLOAD);
        return;
    }
}

// Arrays with a column to search in; the block then makes its parameters.
void prepare_key_row(World& world, Random& random) {
    const int column = random.below(4);
    const XObjectPointerArray& arrays = world.context()->GetObjectListByType(CKCID_DATAARRAY, TRUE);
    for (CKObject** a = arrays.Begin(); a != arrays.End(); ++a)
        static_cast<CKDataArray*>(*a)->SetKeyColumn(column);
    world.block()->CallCallbackFunction(CKM_BEHAVIOREDITED);
}

// A picture and a mouse over it.
void prepare_picture(World& world, Random& random) {
    world.arrange(random);
}
void prepare_mouse(World& world, Random& random) {
    world.arrange(random);
    CKBehavior* block = world.block();
    for (int i = 0; i < block->GetLocalParameterCount(); ++i)
        if (random.chance(50))
            world.set_value(block->GetLocalParameter(i), random, false);
    block->CallCallbackFunction(CKM_BEHAVIORSETTINGSEDITED);
}

const Case kCases[] = {
    {CKGUID(0x36106bd9, 0x51813906), make_extra},                      // TT Extra
    {CKGUID(0x49064205, 0x10e72f7a), prepare_key_row},                // Get Key Row
    {CKGUID(0x014d010b, 0x015d010b), prepare_mouse, false, false, false, true},    // Mouse Waiter
    {CKGUID(0x14d325d1, 0x6748654e), prepare_picture, false, false, false, true},  // TT PushButton2
    {CKGUID(0x7f0517c2, 0x52cc76bb), prepare_picture, false, false, false, true},  // TT Simple Shadow
    {CKGUID(0x35503950, 0x2dde7a65), prepare_interpolator},           // Interpolator
    {CKGUID(0x17d66d26, 0x726b7dec), prepare_test},                   // Test
    {CKGUID(0x2d5d6d01, 0x6a353eb0), prepare_op},                     // Op
    {CKGUID(0x15151652, 0xaeefffd5), prepare_identity},               // Identity
    {CKGUID(0x060a0f8c, 0x09203b5f), nullptr, true},                  // Time Settings: a frame that never ends
    {CKGUID(0x10b16051, 0x26173b39), nullptr, true},                  // Get SubString: lengths that overflow
    {CKGUID(0x72af347c, 0x03da71e1), nullptr, true},                  // Set Physics Globals: endless steps
    {CKGUID(0x7522370e, 0x37ec15ec), nullptr, false, false, true},    // Physicalize
    {CKGUID(0x569d2cc2, 0x3bcb01b9), nullptr, false, false, true},    // the four particle systems
    {CKGUID(0x49957bfe, 0x0ff27ffc), nullptr, false, false, true},
    {CKGUID(0x506b40f7, 0x30852e46), nullptr, false, false, true},
    {CKGUID(0x67c88f47, 0x8880721e), nullptr, false, false, true},
    {CKGUID(0x4bcd2f9d, 0x382652e2), nullptr, false, true},           // Create String: reads the string Clear freed
};

}  // namespace

// The extra point the block wants below its owner: a floor, a centre and six
// small balls, by name, each with a frame that has a script; and in every group
// frames to put where a ball was caught.
void make_extra(World& world, Random& random) {
    world.connect_every_input();  // its row says NeedsSources
    CKContext* context = world.context();
    CKLevel* level = context->GetCurrentLevel();
    const auto make = [&](const char* name, CK3dEntity* parent) {
        auto* e = static_cast<CK3dEntity*>(context->CreateObject(CKCID_3DOBJECT, const_cast<CKSTRING>(name)));
        const VxVector at(random.number(false), random.number(false), random.number(false));
        e->SetPosition(&at);
        e->SetParent(parent);
        level->AddObject(e);
        return e;
    };
    const auto scripted = [&](CK3dEntity* e) {
        char name[] = "Small Script";
        auto* script = static_cast<CKBehavior*>(context->CreateObject(CKCID_BEHAVIOR, name));
        script->SetType(CKBEHAVIORTYPE_SCRIPT);
        script->UseGraph();
        e->AddScript(script);
    };
    auto* point = static_cast<CK3dEntity*>(world.script()->GetOwner());
    make("P_Extra_Point_Floor", point);
    char ball[] = "P_Extra_Point_Ball0";
    const XObjectPointerArray& groups = context->GetObjectListByType(CKCID_GROUP, TRUE);
    for (CKObject** g = groups.Begin(); g != groups.End(); ++g)
        static_cast<CKGroup*>(*g)->Clear();
    for (int i = 0; i <= 6; ++i) {
        ball[18] = static_cast<char>('0' + i);
        scripted(make("Frame", make(ball, point)));
        CK3dEntity* left = make("Hit Frame", nullptr);
        scripted(left);
        for (CKObject** g = groups.Begin(); g != groups.End(); ++g)
            static_cast<CKGroup*>(*g)->AddObject(left);
    }
}

const Case* case_of(CKGUID guid) {
    const Case* c = std::find_if(std::begin(kCases), std::end(kCases), [&](const Case& e) { return CKGUID(e.guid) == guid; });
    return c == std::end(kCases) ? nullptr : c;
}

}  // namespace block_check
