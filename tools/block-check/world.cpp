#include "world.hpp"

#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

#include "CKAll.h"
#include "TT_Gravity_RT/Behaviors/ExtraState.h"
#include "ParameterOperationTypes.h"
#include "bmmo_headless_plugin_registry.h"
#include "sim/null_managers.hpp"

#include "../../src/classes/access.hpp"

// Zeroed memory for the whole program: some of the engine's classes save
// members that nobody has set, and two worlds must be alike.
void* operator new(std::size_t size) {
    if (void* p = std::calloc(1, size ? size : 1))
        return p;
    std::abort();
}
void* operator new[](std::size_t size) { return operator new(size); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

namespace block_check {

std::uint64_t Random::next() {
    std::uint64_t z = (state_ += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

float Random::number(bool wild) {
    using Limits = std::numeric_limits<float>;
    if (wild && chance(10)) {
        const float special[] = {0.0f, -0.0f, Limits::infinity(), -Limits::infinity(), Limits::quiet_NaN(),
                                 std::bit_cast<float>(0x7F800001u), std::bit_cast<float>(0xFFC12345u), Limits::denorm_min(),
                                 -Limits::denorm_min(), Limits::min(), Limits::max(), -Limits::max()};
        const int i = below(static_cast<int>(std::size(special)) + 2);
        return i < static_cast<int>(std::size(special)) ? special[i] : std::bit_cast<float>(static_cast<std::uint32_t>(next()));
    }
    const float unit = static_cast<float>(next() >> 40) / static_cast<float>(1 << 24);
    switch (below(6)) {
    case 0: return static_cast<float>(below(9) - 4);
    case 1: return unit;
    case 2: return (unit - 0.5f) * 2000.0f;
    default: return (unit - 0.5f) * 20.0f;
    }
}

int Random::integer(bool wild) {
    if (wild && chance(10)) {
        const int special[] = {-1, std::numeric_limits<int>::min(), std::numeric_limits<int>::max(), 0x7FFFFF, -100000};
        return special[below(static_cast<int>(std::size(special)))];
    }
    return chance(80) ? below(5) : below(40) - 8;
}

int start_engine() {
    if (CKStartUp() != CK_OK)
        return -1;
    CKPluginManager* plugins = CKGetPluginManager();
    char input[] = "NullInput", sound[] = "NullSound";
    plugins->RegisterStaticPlugin(input, nullptr, input_plugin_info, nullptr, nullptr);
    plugins->RegisterStaticPlugin(sound, nullptr, bmmo::sim::null_sound_manager_plugin_info, nullptr, nullptr);
    for (const auto& p : bmmo::sim::kHeadlessStaticPlugins)
        plugins->RegisterStaticPlugin(const_cast<CKSTRING>(p.name), p.get_info_count, p.get_info, p.get_reader,
                                      p.register_declarations);
    for (int i = 0; i < plugins->GetPluginCount(CKPLUGIN_RENDERENGINE_DLL); ++i) {
        const CKPluginEntry* entry = plugins->GetPluginInfo(CKPLUGIN_RENDERENGINE_DLL, i);
        CKPluginDll* dll = entry ? plugins->GetPluginDllInfo(entry->m_PluginDllIndex) : nullptr;
        const char* name = dll ? dll->m_DllFileName.CStr() : nullptr;
        if (name && std::strstr(name, "CK2_3D"))
            return i;
    }
    return -1;
}

World::World(int render_engine, bool picture) {
    CKCreateContext(&context_, nullptr, render_engine, 0);
    context_->SetVirtoolsVersion(CK_VIRTOOLS_DEV, 0x2000043);
    context_->SetInterfaceMode(FALSE, nullptr, nullptr);
    CKTimeManager* time = context_->GetTimeManager();
    time->SetMinimumDeltaTime(1000.0f / 66.0f);
    time->SetMaximumDeltaTime(1000.0f / 66.0f);
    if (picture) {
        CKRECT size{0, 0, 320, 240};
        picture_ = context_->GetRenderManager()->CreateRenderContext(nullptr, 0, &size, FALSE, 32);
    }
}

World::~World() {
    kernels_.reset();
    context_->ClearAll();
    CKCloseContext(context_);
}

CKObject* World::pick(CK_CLASSID kind, Random& random) const {
    std::vector<CKObject*> fit;
    for (const CK_ID id : objects_)  // the block may have deleted some
        if (CKObject* o = context_->GetObject(id); o && CKIsChildClassOf(o, kind))
            fit.push_back(o);
    const std::uint64_t draw = random.next();
    return fit.empty() ? nullptr : fit[draw % fit.size()];
}

int World::floor_attribute() const {
    return static_cast<CKFloorManager*>(context_->GetManagerByGuid(FLOOR_MANAGER_GUID))->GetFloorAttribute();
}

void World::arrange(Random& random) {
    context_->GetCurrentLevel()->AddRenderContext(picture_, TRUE);
    for (const CK_ID id : objects_) {
        CKObject* o = context_->GetObject(id);
        if (o->GetClassID() == CKCID_2DENTITY) {
            const Vx2DVector at(static_cast<float>(random.below(4) * 20), static_cast<float>(random.below(4) * 20)), size(40.0f, 40.0f);
            static_cast<CK2dEntity*>(o)->SetPosition(at);
            static_cast<CK2dEntity*>(o)->SetSize(size);
        } else if (o->GetClassID() == CKCID_3DOBJECT && random.chance(60)) {
            static_cast<CK3dEntity*>(o)->SetAttribute(floor_attribute());
            const VxVector wide(100.0f, 1.0f, 100.0f);  // so that it is seen, and under the others
            static_cast<CK3dEntity*>(o)->SetScale(&wide);
        }
    }
}

void World::make_objects(Random& random) {
    objects_.clear();
    const auto make = [&](CK_CLASSID kind, const char* name) {
        CKObject* o = context_->CreateObject(kind, const_cast<CKSTRING>(name));
        if (o)
            objects_.push_back(o->GetID());
        return o;
    };
    auto* level = static_cast<CKLevel*>(context_->CreateObject(CKCID_LEVEL, const_cast<CKSTRING>("Level")));
    context_->SetCurrentLevel(level);
    const auto image = [](auto* bitmap, int width, int height) {
        bitmap->Create(width, height, 32);
        if (CKBYTE* pixels = bitmap->LockSurfacePtr())
            std::memset(pixels, 0x7F, static_cast<std::size_t>(width * height * 4));
        bitmap->ReleaseSurfacePtr();
    };
    for (const char* name : {"Texture 1", "Texture 2"})
        image(static_cast<CKTexture*>(make(CKCID_TEXTURE, name)), 8, 8);
    for (const char* name : {"Material 1", "Material 2"})
        static_cast<CKMaterial*>(make(CKCID_MATERIAL, name))->SetTexture0(static_cast<CKTexture*>(pick(CKCID_TEXTURE, random)));
    for (const char* name : {"Mesh 1", "Mesh 2"}) {
        auto* mesh = static_cast<CKMesh*>(make(CKCID_MESH, name));
        mesh->SetVertexCount(8);
        for (int i = 0; i < 8; ++i) {
            VxVector v(i & 1 ? 1.0f : -1.0f, i & 2 ? 1.5f : -0.5f, i & 4 ? 2.0f : -1.0f);
            mesh->SetVertexPosition(i, &v);
        }
        const int corners[12][3] = {{0, 1, 3}, {0, 3, 2}, {4, 6, 7}, {4, 7, 5}, {0, 4, 5}, {0, 5, 1},
                                    {2, 3, 7}, {2, 7, 6}, {0, 2, 6}, {0, 6, 4}, {1, 5, 7}, {1, 7, 3}};
        mesh->SetFaceCount(12);
        for (int i = 0; i < 12; ++i) {
            mesh->SetFaceVertexIndex(i, corners[i][0], corners[i][1], corners[i][2]);
            mesh->SetFaceMaterial(i, static_cast<CKMaterial*>(pick(CKCID_MATERIAL, random)));
        }
        mesh->BuildFaceNormals();
        mesh->BuildNormals();
    }
    CK3dEntity* above = nullptr;
    for (const char* name : {"Ball", "Box", "Frame", "Box 2", "Ball 2"}) {
        auto* e = static_cast<CK3dEntity*>(make(name[0] == 'F' ? CKCID_3DENTITY : CKCID_3DOBJECT, name));
        if (name[0] == 'F')
            e->SetFlags(e->GetFlags() | CK_3DENTITY_FRAME);
        else
            e->SetCurrentMesh(static_cast<CKMesh*>(pick(CKCID_MESH, random)));
        const VxVector at(random.number(false), random.number(false), random.number(false));
        const VxVector size(1.0f + 0.25f * static_cast<float>(random.below(5)), 1.0f, 1.0f);
        const VxQuaternion turned(VxVector(0.6f, 0.8f, 0.0f), random.number(false));
        e->SetPosition(&at);
        e->SetScale(&size);
        e->SetQuaternion(&turned);
        if (above && random.chance(30))
            e->SetParent(above);
        above = e;
    }
    make(CKCID_CAMERA, "Camera");
    make(CKCID_TARGETCAMERA, "Target Camera");
    make(CKCID_LIGHT, "Light");
    auto* curve = static_cast<CKCurve*>(make(CKCID_CURVE, "Curve"));
    for (int i = 0; i < 4; ++i) {
        auto* point = static_cast<CKCurvePoint*>(context_->CreateObject(CKCID_CURVEPOINT));
        const VxVector at(static_cast<float>(i) * 3.0f, random.number(false), random.number(false));
        point->SetPosition(&at);
        curve->AddControlPoint(point);
    }
    curve->Update();
    for (const char* name : {"Sprite", "Sprite 2"})
        image(static_cast<CKSprite*>(make(CKCID_SPRITE, name)), 16, 16);
    image(static_cast<CKSprite*>(make(CKCID_SPRITETEXT, "Text")), 32, 16);
    static_cast<CK2dEntity*>(make(CKCID_2DENTITY, "Button"))->SetMaterial(static_cast<CKMaterial*>(pick(CKCID_MATERIAL, random)));
    make(CKCID_2DENTITY, "Button 2");
    make(CKCID_WAVESOUND, "Sound");
    make(CKCID_WAVESOUND, "Sound 2");
    make(CKCID_CHARACTER, "Character");
    make(CKCID_KEYEDANIMATION, "Animation");
    auto* motion = static_cast<CKObjectAnimation*>(make(CKCID_OBJECTANIMATION, "Motion"));
    if (CKAnimController* positions = motion->CreateController(CKANIMATION_LINPOS_CONTROL))
        for (int i = 0; i < 3; ++i) {
            VxVector at(random.number(false), random.number(false), 0.0f);
            CKPositionKey key(static_cast<float>(i) * 10.0f, at);
            positions->AddKey(&key);
        }
    motion->SetLength(20.0f);
    make(CKCID_SCENE, "Scene");
    make(CKCID_PLACE, "Place");
    for (const char* name : {"Group", "Group 2", "Empty Group"}) {
        auto* group = static_cast<CKGroup*>(make(CKCID_GROUP, name));
        for (int i = 0; name[0] == 'G' && i < 5; ++i)
            group->AddObject(static_cast<CKBeObject*>(pick(CKCID_BEOBJECT, random)));
    }
    for (const char* name : {"Array", "Array 2"}) {
        auto* array = static_cast<CKDataArray*>(make(CKCID_DATAARRAY, name));
        char integer[] = "Integer", number[] = "Number", text[] = "Text", object[] = "Object", vector[] = "Vector";
        array->InsertColumn(-1, CKARRAYTYPE_INT, integer);
        array->InsertColumn(-1, CKARRAYTYPE_FLOAT, number);
        array->InsertColumn(-1, CKARRAYTYPE_STRING, text);
        array->InsertColumn(-1, CKARRAYTYPE_OBJECT, object);
        array->InsertColumn(-1, CKARRAYTYPE_PARAMETER, vector, CKPGUID_VECTOR);
        for (int r = 0; r < 6; ++r) {
            array->AddRow();
            int i = random.below(6);
            float f = random.number(true);
            CK_ID id = pick(CKCID_3DENTITY, random)->GetID();
            char name_of[] = "Text 0";
            name_of[5] = static_cast<char>('0' + random.below(4));
            array->SetElementValue(r, 0, &i, sizeof i);
            array->SetElementValue(r, 1, &f, sizeof f);
            array->SetElementStringValue(r, 2, name_of);
            array->SetElementValue(r, 3, &id, sizeof id);
        }
    }
    std::vector<CKObject*> all;
    for (const CK_ID id : objects_)
        all.push_back(context_->GetObject(id));
    for (CKObject* o : all)
        if (CKIsChildClassOf(o, CKCID_SCENEOBJECT))
            level->AddObject(o);
    CKAttributeManager* attributes = context_->GetAttributeManager();
    char weight[] = "Weight", tag[] = "Tag";
    const CKAttributeType types[] = {attributes->RegisterNewAttributeType(weight, CKPGUID_FLOAT, CKCID_BEOBJECT),
                                     attributes->RegisterNewAttributeType(tag, CKPGUID_NONE, CKCID_BEOBJECT)};
    first_attribute_ = types[0];
    for (CKObject* o : all)
        for (const CKAttributeType type : types)
            if (CKIsChildClassOf(o, CKCID_BEOBJECT) && random.chance(40))
                static_cast<CKBeObject*>(o)->SetAttribute(type);
    for (const char* name : {"Other Script", "Other Script 2"}) {
        auto* script = static_cast<CKBehavior*>(make(CKCID_BEHAVIOR, name));
        script->SetType(CKBEHAVIORTYPE_SCRIPT);
        script->UseGraph();
        static_cast<CKBeObject*>(pick(CKCID_3DOBJECT, random))->AddScript(script);
    }
    char messages[][8] = {"Start", "Stop", "Reset"};
    for (char* name : messages)
        context_->GetMessageManager()->AddMessageType(name);
}

CKParameterLocal* World::source(CKGUID type) {
    CKParameterLocal* p = script_->CreateLocalParameter(const_cast<CKSTRING>("Source"), type);
    if (p)
        sources_.push_back(p->GetID());
    return p;
}

// Everything an input's value can come from in a script.
void World::feed(CKParameterIn* input, Random& random) {
    const CKGUID type = input->GetGUID();
    if (defaults_) {
        CKParameterLocal* value = source(type);
        CKBehaviorPrototype* prototype = CKGetPrototypeFromGuid(block_->GetPrototypeGuid());
        const int pos = block_->GetInputParameterPosition(input);
        if (pos >= 0 && pos < prototype->GetInParameterCount())
            if (char* text = prototype->GetInParameterList()[pos]->DefaultValueString)
                value->SetStringValue(text);
        if (context_->GetParameterManager()->TypeToClassID(value->GetType()))
            set_value(value, random, false);
        input->SetDirectSource(value);
        return;
    }
    if (random.chance(6) && !connected_) {
        input->SetDirectSource(nullptr);  // not connected
        return;
    }
    if (block_->GetOutputParameterCount() > 0 && random.chance(5)) {
        CKParameterOut* own = block_->GetOutputParameter(random.below(block_->GetOutputParameterCount()));
        if (own->GetGUID() == type) {
            input->SetDirectSource(own);
            return;
        }
    }
    CKParameter* from = nullptr;
    if (random.chance(15))
        for (const CK_ID id : sources_)
            if (auto* p = static_cast<CKParameter*>(context_->GetObject(id)); p && p->GetGUID() == type)
                from = p;
    if (!from)
        from = source(type);
    if (!from)
        return;
    if (random.chance(10)) {  // through an input of the script
        CKParameterIn* outer = script_->CreateInputParameter(const_cast<CKSTRING>("Outer"), type);
        outer->SetDirectSource(from);
        input->ShareSourceWith(outer);
        return;
    }
    if (type == CKPGUID_FLOAT && random.chance(10)) {  // computed when read
        auto* sum = static_cast<CKParameterOperation*>(context_->CreateObject(CKCID_PARAMETEROPERATION));
        sum->Reconstruct(const_cast<CKSTRING>("Sum"), CKOGUID_ADDITION, type, type, type);
        script_->AddParameterOperation(sum);
        sum->GetInParameter1()->SetDirectSource(from);
        sum->GetInParameter2()->SetDirectSource(from);
        input->SetDirectSource(sum->GetOutParameter());
        return;
    }
    input->SetDirectSource(from);
}

// Everything an output can be connected to.
void World::drain(CKParameterOut* output, Random& random) {
    for (int n = random.below(3); n > 0; --n) {
        CKGUID type = output->GetGUID();
        if (type == CKPGUID_INT && random.chance(20))
            type = CKPGUID_BOOL;
        CKParameter* to = nullptr;
        if (random.chance(20)) {  // an output further out, with a destination of its own
            CKParameterOut* outer = script_->CreateOutputParameter(const_cast<CKSTRING>("Outer"), type);
            if (outer)
                outer->AddDestination(script_->CreateLocalParameter(const_cast<CKSTRING>("Beyond"), type), FALSE);
            to = outer;
            if (outer)
                watched_.push_back(outer->GetDestination(0)->GetID());
        } else {
            to = script_->CreateLocalParameter(const_cast<CKSTRING>("Destination"), type);
        }
        if (!to)
            continue;
        output->AddDestination(to, FALSE);
        watched_.push_back(to->GetID());
    }
}

void World::wire(Random& random) {
    const CKDWORD flags = block_->GetFlags();
    const CKGUID extra[] = {CKPGUID_INT, CKPGUID_FLOAT, CKPGUID_VECTOR, CKPGUID_3DENTITY, CKPGUID_STRING};
    char name[] = "Extra";
    if (flags & CKBEHAVIOR_VARIABLEINPUTS)
        for (int n = random.below(4); n > 0; --n)
            block_->CreateInput(name);
    if (flags & CKBEHAVIOR_VARIABLEOUTPUTS)
        for (int n = random.below(4); n > 0; --n)
            block_->CreateOutput(name);
    if (flags & CKBEHAVIOR_VARIABLEPARAMETERINPUTS)
        for (int n = random.below(4); n > 0; --n)
            block_->CreateInputParameter(name, extra[random.below(5)]);
    if (flags & CKBEHAVIOR_VARIABLEPARAMETEROUTPUTS)
        for (int n = random.below(3); n > 0; --n)
            block_->CreateOutputParameter(name, extra[random.below(4)]);  // no string: its size is its value's
}

bool World::build(CKGUID guid, const std::function<void(World&, Random&)>& prepare, bool defaults, Random& random) {
    defaults_ = defaults;
    connected_ = false;
    block_ = nullptr;
    linked_ = nullptr;
    mouse(context_) = {};
    sources_.clear();
    watched_.clear();
    context_->Reset();
    context_->ClearAll();
    make_objects(random);

    CKObjectDeclaration* declaration = CKGetObjectDeclarationFromGuid(guid);
    if (!declaration)
        return false;
    const CK_CLASSID owner_class = declaration->GetCompatibleClassId();
    CKObject* owner = pick(CKIsChildClassOf(owner_class, CKCID_BEOBJECT) ? owner_class : CKCID_3DOBJECT, random);
    for (const CK_ID id : objects_)  // of the very class, where there is one: the particle systems want a frame
        if (context_->GetObject(id)->GetClassID() == owner_class)
            owner = context_->GetObject(id);
    if (!owner)
        return false;
    script_ = static_cast<CKBehavior*>(context_->CreateObject(CKCID_BEHAVIOR, const_cast<CKSTRING>("Script")));
    script_->SetType(CKBEHAVIORTYPE_SCRIPT);
    script_->UseGraph();
    if (static_cast<CKBeObject*>(owner)->AddScript(script_) != CK_OK)
        return false;
    CKBehavior* block = static_cast<CKBehavior*>(context_->CreateObject(CKCID_BEHAVIOR, const_cast<CKSTRING>("Block")));
    if (block->InitFromGuid(guid) != CK_OK || script_->AddSubBehavior(block) != CK_OK)
        return false;
    block_ = block;
    block_id_ = block->GetID();
    block_->CallCallbackFunction(CKM_BEHAVIORCREATE);

    if (!defaults)
        wire(random);
    if (prepare) {
        prepare(*this, random);
    } else if (!defaults) {
        for (int i = 0; i < block_->GetLocalParameterCount(); ++i)
            if (block_->IsLocalParameterSetting(i) && random.chance(60))
                set_value(block_->GetLocalParameter(i), random, false);
        block_->CallCallbackFunction(CKM_BEHAVIORSETTINGSEDITED);
        block_->CallCallbackFunction(CKM_BEHAVIOREDITED);
        if (random.chance(20)) {  // as an old file has it
            block_->SetVersion(0x00010000);
            block_->CallCallbackFunction(CKM_BEHAVIORLOAD);
        }
    }
    if ((block_->GetFlags() & CKBEHAVIOR_TARGETABLE) && random.chance(60)) {
        block_->UseTarget(TRUE);
        CKParameterIn* target = block_->GetTargetParameter();
        if (target && !defaults && random.chance(15)) {  // an object of any class, for good: GetTarget asks
            CKParameterLocal* any = script_->CreateLocalParameter(const_cast<CKSTRING>("Any Object"), target->GetGUID());
            const CK_ID id = pick(CKCID_OBJECT, random)->GetID();
            any->SetValue(&id, sizeof id);
            target->SetDirectSource(any);
        } else if (target) {
            feed(target, random);
        }
    }
    for (int i = 0; i < block_->GetInputParameterCount(); ++i)
        feed(block_->GetInputParameter(i), random);
    for (int i = 0; i < block_->GetOutputParameterCount(); ++i)
        drain(block_->GetOutputParameter(i), random);
    context_->Play();
    context_->Process();
    script_->Activate(FALSE);
    block_->CallCallbackFunction(CKM_BEHAVIORRESET);
    return true;
}

void World::install(const std::vector<reck2::blocks::Kernel>& kernels) {
    if (!kernels_) {
        reck2::own::Scripts& scripts = scripts_of(context_);
        kernels_ = std::make_unique<reck2::blocks::Kernels>(scripts.module, scripts.nodes, kernels);
    }
    linked_ = &kernels_->link(block_);
}

void World::set_value(CKParameter* p, Random& random, bool wild) {
    CKParameterManager* types = context_->GetParameterManager();
    const CKParameterType type = p->GetType();
    if (types->IsDerivedFrom(p->GetGUID(), CKPGUID_STRING)) {
        const char* texts[] = {"", "Ball", "Text 1", "12", "-3.5", "a,b;c", "Group", "Sound.wav", "x*2+1", "1,2,3"};
        p->SetStringValue(const_cast<CKSTRING>(texts[random.below(static_cast<int>(std::size(texts)))]));
        return;
    }
    if (const CK_CLASSID kind = types->TypeToClassID(type)) {
        CKObject* o = random.chance(wild ? 85 : 97) ? pick(kind, random) : nullptr;
        const CK_ID id = o ? o->GetID() : 0;
        p->SetValue(&id, sizeof id);
        return;
    }
    if (CKStructStruct* s = types->GetStructDescByType(type)) {
        const CK_ID* parts = static_cast<const CK_ID*>(p->GetReadDataPtr(FALSE));
        for (int i = 0; parts && i < s->GetNumSubParam(); ++i)
            if (auto* part = static_cast<CKParameter*>(context_->GetObject(parts[i])))
                set_value(part, random, wild);
        return;
    }
    if (p->GetGUID() == CKPGUID_OBJECTARRAY) {
        XObjectArray* list = nullptr;
        p->GetValue(&list);
        if (list && list->Size() < 8)
            if (CKObject* o = pick(CKCID_BEOBJECT, random))
                list->PushBack(o->GetID());
        return;
    }
    if (p->GetGUID() == CKPGUID_2DCURVE) {
        CK2dCurve* curve = nullptr;
        p->GetValue(&curve);
        if (curve && curve->GetControlPointCount() == 2)
            curve->AddControlPoint(Vx2DVector(0.25f + 0.1f * static_cast<float>(random.below(5)), random.number(false) * 0.1f));
        return;
    }
    if (is_pointer(p))
        return;
    int value = 0;
    CKEnumStruct* names = types->GetEnumDescByType(type);
    CKFlagsStruct* bits = types->GetFlagsDescByType(type);
    if (names && names->GetNumEnums() > 0) {
        value = names->GetEnumValue(random.below(names->GetNumEnums()));
    } else if (bits && bits->GetNumFlags() > 0) {
        for (int i = 0; i < bits->GetNumFlags(); ++i)
            if (random.chance(40))
                value |= bits->GetFlagValue(i);
    } else if (p->GetGUID() == CKPGUID_BOOL) {
        value = random.below(2);
    } else if (p->GetGUID() == CKPGUID_MESSAGE) {
        value = random.below(context_->GetMessageManager()->GetMessageTypeCount());
    } else if (p->GetGUID() == CKPGUID_ATTRIBUTE) {
        value = first_attribute_ + random.below(2);
    } else if (p->GetGUID() == CKPGUID_KEY) {
        value = random.below(8);
    } else if (p->GetGUID() == CKPGUID_CLASSID) {
        const CK_CLASSID some[] = {CKCID_3DENTITY, CKCID_3DOBJECT, CKCID_GROUP, CKCID_MATERIAL, CKCID_DATAARRAY};
        value = some[random.below(5)];
    } else if (p->GetGUID() == CKPGUID_PARAMETERTYPE) {
        const CKGUID some[] = {CKPGUID_INT, CKPGUID_FLOAT, CKPGUID_VECTOR, CKPGUID_3DENTITY, CKPGUID_STRING};
        value = types->ParameterGuidToType(some[random.below(5)]);
    } else if (types->IsDerivedFrom(p->GetGUID(), CKPGUID_INT) || p->GetDataSize() < 4) {
        value = random.integer(wild);
    } else {
        std::vector<float> values(static_cast<std::size_t>(p->GetDataSize()) / 4);
        for (float& f : values)
            f = random.number(wild);
        if (types->IsDerivedFrom(p->GetGUID(), CKPGUID_TIME))
            values[0] = std::fabs(values[0]) * 20.0f;
        p->SetValue(values.data(), static_cast<int>(values.size() * 4));
        return;
    }
    p->SetValue(&value, p->GetDataSize() < 4 ? p->GetDataSize() : 4);
}

void World::stir(Random& random, bool wild, bool one_input) {
    if (picture_) {
        Mouse& m = mouse(context_);
        if (random.chance(50))
            m.position = Vx2DVector(static_cast<float>(random.below(6) * 20), static_cast<float>(random.below(6) * 20));
        m.wheel = random.chance(20) ? 1.0f : 0.0f;
        for (CKBOOL& down : m.down)
            if (random.chance(30))
                down = !down;
        picture_->Render();  // the last frame's: Process() drops what blocks hung on it
    }
    if (unsigned char* keys = bmmo::sim::null_input_keyboard_state(context_))
        for (int k = 0; k < 8; ++k)
            if (random.chance(30))
                keys[k] = keys[k] & KS_PRESSED ? KS_RELEASED : KS_PRESSED;
    if (random.chance(50)) {
        CKMessageManager* messages = context_->GetMessageManager();
        const int type = random.below(messages->GetMessageTypeCount());
        if (CKObject* to = random.chance(70) ? script_->GetOwner() : pick(CKCID_BEOBJECT, random))
            messages->SendMessageSingle(type, static_cast<CKBeObject*>(to));
    }
    context_->GetTimeManager()->ChangeLimitOptions(CK_FRAMERATE_FREE, CK_BEHRATE_SYNC);  // no waiting (Time Settings)
    context_->Process();
    if (!context_->GetObject(block_id_)) {
        block_ = nullptr;
        return;
    }
    woken_ = active_outputs();
    for (const CK_ID id : sources_)
        if (auto* p = static_cast<CKParameter*>(context_->GetObject(id)); p && !defaults_ && random.chance(40))
            set_value(p, random, wild);
    if (const int n = block_->GetInputParameterCount(); n > 0 && !defaults_ && random.chance(5))
        feed(block_->GetInputParameter(random.below(n)), random);
    if (const int n = block_->GetOutputParameterCount(); n > 0 && !defaults_ && random.chance(3))
        drain(block_->GetOutputParameter(random.below(n)), random);
    const int only = random.below(4);
    for (int i = 0; i < block_->GetInputCount(); ++i) {
        const bool on = random.chance(i == 0 ? 60 : 25);
        block_->ActivateInput(i, one_input ? i == only : on);
    }
    for (int i = 0; i < block_->GetOutputCount(); ++i)  // seldom one open already, as a message leaves it
        block_->ActivateOutput(i, random.chance(3));
    block_->ModifyFlags(CKBEHAVIOR_ACTIVE, 0);  // as the graph does before it calls a block
}

namespace {

// A block that reads an input without a source into a variable it has not set
// goes on with what was on the stack (block-table.md section 6). That is made
// the same for both functions.
#ifdef _MSC_VER
__declspec(noinline)
#else
__attribute__((noinline))
#endif
void clear_stack() {
    volatile unsigned char below[48 * 1024];
    for (volatile unsigned char& b : below)
        b = 0;
}

}  // namespace

int World::execute(float delta) {
    by_kernel_ = linked_ && kernels_->ready(*linked_);  // before the stack is cleared
    clear_stack();
    context_->m_BehaviorContext.DeltaTime = delta;
    int result;
    if (by_kernel_) {
        kernels_->run(*linked_, result_);
        result = result_.again ? CKBR_ACTIVATENEXTFRAME : CKBR_OK;
    } else {
        result = call(block_);
    }
    if (!context_->GetObject(block_id_))
        block_ = nullptr;  // it deleted itself (Object Delete)
    return result;
}

namespace {

int guarded(CKBEHAVIORFCT function, CKContext* context) {
#if defined(_MSC_VER)
    __try {
        return function(context->m_BehaviorContext);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return CKBR_OK;
    }
#else
    return function(context->m_BehaviorContext);
#endif
}

}  // namespace

int call(CKBehavior* block) {
    CKContext* const context = block->GetCKContext();
    const CK_ID id = block->GetID();
    context->m_BehaviorContext.Behavior = block;
    const int result = guarded(block->GetFunction(), context);
    if (!(result & CKBR_ACTIVATENEXTFRAME) && context->GetObject(id))
        block->ModifyFlags(0, CKBEHAVIOR_ACTIVE);
    return result;
}

void close_outputs(CKBehavior* block) {
    for (int i = 0; i < block->GetOutputCount(); ++i)
        block->ActivateOutput(i, FALSE);
}

reck2::own::Scripts& scripts_of(CKContext* context) {
    return reck2::own::Access::engine(context).scripts;
}

void World::scan() {
    if (block_)
        close_outputs(block_);
}

void World::leave_open() {
    if (block_)
        reck2::blocks::Kernels::leave_open(block_, result_.opened);
}

std::uint64_t World::active_inputs() const {
    std::uint64_t active = 0;
    for (int i = 0; block_ && i < block_->GetInputCount(); ++i)
        active |= std::uint64_t{block_->IsInputActive(i) != FALSE} << i;
    return active;
}

std::uint64_t World::active_outputs() const {
    std::uint64_t active = 0;
    for (int i = 0; block_ && i < block_->GetOutputCount(); ++i)
        active |= std::uint64_t{block_->IsOutputActive(i) != FALSE} << i;
    return active;
}

bool is_pointer(CKParameter* p) {
    CKParameterManager* types = p->GetCKContext()->GetParameterManager();
    const CKGUID type = p->GetGUID();
    return types->IsDerivedFrom(type, CKPGUID_POINTER) || types->IsDerivedFrom(type, CKPGUID_VOIDBUF) ||
           types->IsDerivedFrom(type, CKPGUID_2DCURVE) || types->IsDerivedFrom(type, CKPGUID_STATECHUNK) ||
           type == CKPGUID_OBJECTARRAY || type == CKPGUID_COPYDEPENDENCIES || type == CKPGUID_DELETEDEPENDENCIES ||
           type == CKPGUID_SAVEDEPENDENCIES || type == CKPGUID_REPLACEDEPENDENCIES;
}

namespace {

void add(std::string& out, const void* data, std::size_t size) {
    out.append(static_cast<const char*>(data), size);
}

void add_value(std::string& out, CKParameter* p) {
    if (!p)
        return;
    const int size = p->GetDataSize();
    add(out, &size, sizeof size);
    const void* data = p->GetReadDataPtr(FALSE);
    auto* block = p->GetGUID() == CKPGUID_VOIDBUF ? CKBehavior::Cast(p->GetOwner()) : nullptr;
    // The two contexts use different lifetime numbers. Compare the ID and whether
    // that lifetime still resolves, together with all the other bytes of the local.
    if (block && block->GetPrototypeGuid() == CKGUID(0x36106bd9, 0x51813906) && block->GetLocalParameter(1) == p) {
        if (data && size == sizeof(TTExtra::SmallBalls)) {
            auto balls = *static_cast<const TTExtra::SmallBalls*>(data);
            for (auto& item : balls.items)
                item.lifetime = item.Resolve(p->GetCKContext()) != nullptr;
            add(out, &balls, sizeof balls);
        }
        return;
    }
    const bool plain = block && block->GetPrototypeGuid() == CKGUID(0x7f0517c2, 0x52cc76bb) && block->GetLocalParameter(0) == p;
    if (data && (plain || !is_pointer(p)))
        add(out, data, static_cast<std::size_t>(size));
}

bool has_values(CKDataArray* array) {
    for (int c = 0; c < array->GetColumnCount(); ++c)
        if (array->GetColumnType(c) == CKARRAYTYPE_PARAMETER &&
            array->GetColumnParameterGuid(c) != CKPGUID_VECTOR)
            return true;
    return false;
}

}  // namespace

void World::observe(std::string& out) const {
    out.clear();
    if (!block_)
        return;
    for (int i = 0; i < block_->GetInputParameterCount(); ++i)
        if (CKParameterIn* in = block_->GetInputParameter(i))
            add_value(out, in->GetRealSource());
    for (int i = 0; i < block_->GetOutputParameterCount(); ++i)
        add_value(out, block_->GetOutputParameter(i));
    for (int i = 0; i < block_->GetLocalParameterCount(); ++i)
        add_value(out, block_->GetLocalParameter(i));
    for (const CK_ID id : watched_)
        add_value(out, static_cast<CKParameter*>(context_->GetObject(id)));
    CKTimeManager* time = context_->GetTimeManager();
    const float rates[] = {time->GetTimeScaleFactor(), time->GetFrameRateLimit(), time->GetMinimumDeltaTime()};
    add(out, rates, sizeof rates);
}

void World::observe_calls(std::string& out) const {
    out.clear();
    if (!block_)
        return;
    const CKDWORD flags = block_->GetFlags();
    add(out, &flags, sizeof flags);
    const auto port = [&](CKBehaviorIO* io) {
        const CKDWORD word = io->GetObjectFlags();
        add(out, &word, sizeof word);
    };
    for (int i = 0; i < block_->GetInputCount(); ++i)
        port(block_->GetInput(i));
    for (int i = 0; i < block_->GetOutputCount(); ++i)
        port(block_->GetOutput(i));
}

void World::observe_all(std::vector<std::string>& out) const {
    out.clear();
    int left = context_->GetObjectCount();
    for (CK_ID id = 1; left > 0 && id < 1000000; ++id) {
        CKObject* o = context_->GetObject(id);
        if (!o)
            continue;
        --left;
        std::string& state = out.emplace_back(std::to_string(id) + " class " + std::to_string(o->GetClassID()) + " ");
        state += (o->GetName() ? o->GetName() : "");
        state += '\0';
        // CK2 cannot save a structure's value on its own, and observe() reads
        // the block's. A floor has one for an attribute.
        if (CKIsChildClassOf(o, CKCID_BEHAVIOR) ||
            (CKIsChildClassOf(o, CKCID_3DOBJECT) && static_cast<CKBeObject*>(o)->HasAttribute(floor_attribute())))
            continue;
        if (CKIsChildClassOf(o, CKCID_PARAMETER)) {
            add_value(state, static_cast<CKParameter*>(o));
            continue;
        }
        if (CKIsChildClassOf(o, CKCID_DATAARRAY) && has_values(static_cast<CKDataArray*>(o)))
            continue;
        if (CKStateChunk* chunk = CKSaveObjectState(o)) {
            std::string bytes(static_cast<std::size_t>(chunk->ConvertToBuffer(nullptr)), '\0');
            chunk->ConvertToBuffer(bytes.data());
            state += bytes;
            DeleteCKStateChunk(chunk);
        }
    }
}

}  // namespace block_check
