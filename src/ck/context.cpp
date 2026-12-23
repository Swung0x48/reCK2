#include "reck2/ck/context.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "handles.hpp"
#include "managers.hpp"
#include "reck2/program/edit.hpp"
#include "reck2/program/flags.hpp"
#include "reck2/state/edits.hpp"

// The operation library's entry points under CK_LIB (ParameterOperations.cpp).
void CKParamOpInitializeOperationTypes(CKContext* context);
void CKParamOpInitializeOperationFunctions(CKContext* context);

// CKContext's own constructor and destructor. reCK2 keeps nothing in the
// header's fields yet: every pointer and number starts at zero, except the
// behaviour context's Context; the manager table is reck2::ck::Context's.
// The arguments are kept where CKContext::CKContext keeps them
// (CKContext.cpp). The behaviour context is filled in the body: its own
// constructor nulls only four of its fields, and value-initialising it would
// not zero the rest.
CKContext::CKContext(WIN_HANDLE iWin, int iRenderEngine, CKDWORD Flags)
    : m_ObjectManager(),
      m_ParameterManager(),
      m_AttributeManager(),
      m_TimeManager(),
      m_MessageManager(),
      m_BehaviorManager(),
      m_PathManager(),
      m_RenderManager(),
      m_Stats(),
      m_ProfileStats(),
      m_ProfilingEnabled(),
      m_GlobalImagesSaveOptions(),
      m_GlobalSoundsSaveOptions(),
      m_GlobalImagesSaveFormat(),
      m_FileWriteMode(),
      m_DebugContext(),
      m_MainWindow(iWin),
      m_InterfaceMode(),
      m_VirtoolsVersion(),
      m_VirtoolsBuild(),
      m_UICallBackFct(),
      m_InterfaceModeData(),
      m_Playing(),
      m_Reseted(),
      m_DeferDestroyObjects(),
      m_CurrentLevel(),
      m_InLoad(),
      m_Saving(),
      m_Init(),
      m_InitManagerOnRegister(),
      m_InClearAll(),
      m_RunTime(),
      m_UserProfileTime(),
      m_StartOptions(Flags),
      m_TempPathBuffer(),
      m_TempPathBufferAlt(),
      m_GeneralLoadMode(),
      m_3DObjectsLoadMode(),
      m_MeshLoadMode(),
      m_MatTexturesLoadMode(),
      m_UserLoadCallBack(),
      m_UserLoadCallBackArgs(),
      m_SelectedRenderEngine(static_cast<CKDWORD>(iRenderEngine)),
      m_CurrentManager(),
      m_DependenciesContext(this),
      m_DestroyObjectFlag(),
      m_GeneralRenameOption(),
      m_MatTexturesRenameOption(),
      m_CompressionLevel(),
      field_494(),
      field_498(),
      field_49C(),
      field_4A0(),
      m_PVInformation(),
      m_InDynamicCreationMode() {
    // CKContext::CKContext: Context is the context itself, the manager
    // pointers follow the managers (reck2::ck::Context sets the parameter
    // manager's). The reference leaves Behavior, DeltaTime and the callback
    // fields unset; here they start at zero.
    m_BehaviorContext.Behavior = nullptr;
    m_BehaviorContext.DeltaTime = 0.0f;
    m_BehaviorContext.Context = this;
    m_BehaviorContext.ParameterManager = nullptr;
    m_BehaviorContext.MessageManager = nullptr;
    m_BehaviorContext.AttributeManager = nullptr;
    m_BehaviorContext.TimeManager = nullptr;
    m_BehaviorContext.CallbackMessage = 0;
    m_BehaviorContext.CallbackArg = nullptr;
}

CKContext::~CKContext() = default;

CKParameterManager* CKContext::GetParameterManager() {
    return m_ParameterManager;
}

// CKContext.cpp OutputToConsole: nothing without an interface callback, which
// no reCK2 context has.
CKERROR CKContext::OutputToConsole(CKSTRING str, CKBOOL bBeep) {
    if (!m_UICallBackFct)
        return CK_OK;
    CKUICallbackStruct cbs;
    cbs.Reason = CKUIM_OUTTOCONSOLE;
    cbs.DoBeep = bBeep;
    cbs.ConsoleString = str;
    return m_UICallBackFct(cbs, m_InterfaceModeData);
}

// CKGlobals.cpp CKCreateContext / CKCloseContext, without the plugin manager
// (CK clamps the render engine to the plugins it has) and the managers' start
// (OnCKInit), which reCK2 does not do (managers.cpp).
CKERROR CKCreateContext(CKContext** iContext, WIN_HANDLE iWin, int iRenderEngine, CKDWORD Flags) {
    if (!iContext) return CKERR_INVALIDPARAMETER;
    *iContext = new reck2::ck::Context(iWin, iRenderEngine, Flags);
    return CK_OK;
}

CKERROR CKCloseContext(CKContext* context) {
    if (!context) return CKERR_INVALIDPARAMETER;
    delete &reck2::ck::context_of(*context);  // CKContext's destructor is not virtual
    return CK_OK;
}

namespace reck2::ck {

namespace pg = reck2::program;

namespace {

// The handle classes by entry kind; nullptr for a kind without one yet.
CKObject* make_handle(Context& context, const pg::Module& m, pg::Ref entry) {
    const char* name = nullptr;
    const auto named = [&name](const pg::Name& n) { name = n ? n->c_str() : nullptr; };
    switch (m.kind(entry).value_or(pg::Kind::Prototype)) {
    case pg::Kind::Behavior:
        named(m.behavior(m.as_behavior(entry))->name);
        return new CKBehavior(&context, name);
    case pg::Kind::ParamIn:
        named(m.param_in(m.as_param_in(entry))->name);
        return new ParamInHandle(&context, name);
    case pg::Kind::Param: {
        const pg::Param& p = *m.param(m.as_param(entry));
        named(p.name);
        if (p.cls == pg::ParamClass::Out)
            return new ParamOutHandle(&context, name);
        return new ParamLocalHandle(&context, name);
    }
    case pg::Kind::Operation:
        named(m.operation(m.as_operation(entry))->name);
        return new OperationHandle(&context, name);
    default:
        return nullptr;
    }
}

// The fields every entry shares with CKObject.
struct Common {
    std::uint32_t object_id;
    std::uint32_t object_flags;
    const pg::Name* name;
};

std::optional<Common> common_of(const pg::Module& m, pg::Ref entry) {
    const auto of = [](const auto* e) -> std::optional<Common> {
        if (!e)
            return std::nullopt;
        return Common{e->object_id, e->object_flags, &e->name};
    };
    switch (m.kind(entry).value_or(pg::Kind::Prototype)) {
    case pg::Kind::Behavior:
        return of(m.behavior(m.as_behavior(entry)));
    case pg::Kind::ParamIn:
        return of(m.param_in(m.as_param_in(entry)));
    case pg::Kind::Param:
        return of(m.param(m.as_param(entry)));
    case pg::Kind::Operation:
        return of(m.operation(m.as_operation(entry)));
    default:
        return std::nullopt;
    }
}

// m_ObjectFlags of a handle: the entry's program bits, except NAMESHARED. A
// handle owns a copy of its name (CKObject's constructor), which ~CKObject
// frees only without that bit.
std::uint32_t handle_flags(std::uint32_t object_flags) {
    return object_flags & ~pg::object_flags::NameShared;
}

bool same_name(const char* have, const pg::Name& want) {
    return want ? have && std::strcmp(have, want->c_str()) == 0 : have == nullptr;
}

CK_CLASSID class_of(const pg::Module& m, pg::Ref entry) {
    switch (m.kind(entry).value_or(pg::Kind::Prototype)) {
    case pg::Kind::Behavior:
        return CKCID_BEHAVIOR;
    case pg::Kind::ParamIn:
        return CKCID_PARAMETERIN;
    case pg::Kind::Param:
        return m.param(m.as_param(entry))->cls == pg::ParamClass::Out ? CKCID_PARAMETEROUT : CKCID_PARAMETERLOCAL;
    case pg::Kind::Operation:
        return CKCID_PARAMETEROPERATION;
    default:
        return 0;
    }
}

}  // namespace

Context::Context(WIN_HANDLE window, int render_engine, CKDWORD flags) : CKContext(window, render_engine, flags) {
    add_builtin_types(vm_.types);
    parameters_ = std::make_unique<CKParameterManager>(this);
    m_ParameterManager = parameters_.get();
    m_BehaviorContext.ParameterManager = parameters_.get();
    // The operation library is a manager plug-in in CK; its InitInstance runs
    // these two when the context starts (ParamOp_InitInstance).
    CKParamOpInitializeOperationTypes(this);
    CKParamOpInitializeOperationFunctions(this);
    // The plug-ins' managers (TT_Toolbox_RT.cpp CreateTimeManager); each
    // registers itself.
    tt_time_ = std::make_unique<TtTimeManager>(this);
    input_ = std::make_unique<InputManager>(this);
    collision_ = std::make_unique<CollisionManager>(this);
    for (const RealBlock& row : real_blocks())
        if (std::optional<Declared> d = declare(row))
            prototypes_.push_back(std::move(*d));
}

Context::~Context() = default;

const Declared* Context::prototype(CKGUID guid) const {
    for (const Declared& d : prototypes_)
        if (d.declaration->GetGuid() == guid)
            return &d;
    return nullptr;
}

// CKObjectManager::RegisterObject, the creation half: the next `count`
// CK_IDs are the ones after the last handed out, and their rows must be free
// (they are, unless the table was filled from outside).
bool Context::ids_free(std::size_t count) const {
    for (std::size_t k = 1; k <= count; ++k)
        if (vm_.objects.contains(vm_.last_object_id + static_cast<std::uint32_t>(k)))
            return false;
    return true;
}

// The next CK_ID on a new entry, and its row (CKObject::CKObject registers
// the object as it is constructed). ids_free first.
void Context::add_object(pg::Ref entry) {
    const std::uint32_t id = ++vm_.last_object_id;
    pg::set_object_id(vm_.module, entry, id);
    vm_.objects[id] = {entry, nullptr};
}

CKBehavior* Context::create_behavior(CKSTRING name) {
    if (!ids_free(1))
        return nullptr;
    const pg::BehaviorId b = vm_.module.new_behavior(name ? pg::NameView(name) : pg::NameView());
    add_object(b);
    vm_.store.sync(vm_.module);
    return behavior(b);
}

namespace {

// What InitFromPrototype creates from a prototype, as the program's
// description, and the CK descriptions of the output and local parameters it
// creates, whose defaults it writes. CKContext::CreateCKParameterIn and
// CreateCKParameterLocal create nothing for a type the parameter manager does
// not know (CheckParamTypeValidity), so such an input or local parameter is
// left out; CreateCKParameterOut creates the parameter without a type (its
// GUID reads 0).
struct Described {
    pg::PrototypeDesc desc;
    std::vector<const CKPARAMETER_DESC*> outputs;
    std::vector<const CKPARAMETER_DESC*> locals;
};

pg::Name name_of(CKSTRING s) {
    return s ? pg::Name(s) : pg::Name();
}

Described describe(CKBehaviorPrototype& proto, const value::TypeRegistry& types) {
    Described r;
    pg::PrototypeDesc& d = r.desc;
    const char* name = proto.GetName();
    d.name = name ? name : "";
    d.behavior_flags = static_cast<std::uint32_t>(proto.GetBehaviorFlags());
    d.apply_to = static_cast<std::uint32_t>(proto.GetApplyToClassID());
    d.has_function = proto.GetFunction() != nullptr;
    d.has_callback = proto.GetBehaviorCallbackFct() != nullptr;
    for (int i = 0; i < proto.GetInputCount(); ++i)
        d.inputs.push_back({name_of(proto.GetInIOList()[i]->Name), proto.GetInIOList()[i]->Flags});
    for (int i = 0; i < proto.GetOutputCount(); ++i)
        d.outputs.push_back({name_of(proto.GetOutIOList()[i]->Name), proto.GetOutIOList()[i]->Flags});
    const auto type_of = [&types](CKGUID g) -> std::optional<pg::Guid> {
        const pg::Guid t{g.d1, g.d2};
        return types.type(t) ? std::optional<pg::Guid>(t) : std::nullopt;
    };
    for (int i = 0; i < proto.GetInParameterCount(); ++i) {
        const CKPARAMETER_DESC& p = *proto.GetInParameterList()[i];
        if (const auto t = type_of(p.Guid))
            d.input_params.push_back({name_of(p.Name), *t});
    }
    for (int i = 0; i < proto.GetOutParameterCount(); ++i) {
        const CKPARAMETER_DESC& p = *proto.GetOutParameterList()[i];
        d.output_params.push_back({name_of(p.Name), type_of(p.Guid).value_or(pg::Guid{})});
        r.outputs.push_back(&p);
    }
    for (int i = 0; i < proto.GetLocalParameterCount(); ++i) {
        const CKPARAMETER_DESC& p = *proto.GetLocalParameterList()[i];
        if (const auto t = type_of(p.Guid)) {
            d.local_params.push_back({name_of(p.Name), *t});
            r.locals.push_back(&p);
        }
    }
    return r;
}

// The default of a new output or local parameter (InitFromPrototype): its
// text through SetStringValue, else its bytes through SetValue, else none.
// An input parameter gets none, and a setting is created as a plain local
// parameter (no CK_PARAMETEROUT_SETTINGS). CK ignores the result; here a
// default that cannot be written makes InitFromPrototype return the error
// (the objects made so far stay), because reCK2 gives a string function only
// to the types the compiled blocks need (types.cpp), so an instance never
// silently differs from CK's. On an output parameter without a type CK's
// SetStringValue fails and the failure is dropped, so a text default writes
// nothing there; a bytes default is written (CKParameter::SetValue has no
// type check).
CKERROR write_default(CKParameter* p, const CKPARAMETER_DESC& d) {
    if (!p)
        return CKERR_INVALIDOBJECT;
    if (d.DefaultValueString)
        return p->SetStringValue(d.DefaultValueString);
    if (d.DefaultValue && d.DefaultValueSize)
        return p->SetValue(d.DefaultValue, d.DefaultValueSize);
    return CK_OK;
}

}  // namespace

// CKBehavior.cpp InitFromPrototype, step by step: the name and the function
// and callback (program::init_from_prototype, which also takes the
// prototype's behaviour flags and class), the version from the block's
// object declaration (0x10000 without one; CKGetObjectDeclarationFromGuid
// is the context's table here), then the IOs and parameters in creation
// order, each a new object with the next CK_ID, then the defaults.
CKERROR Context::init_from_prototype(pg::BehaviorId block, CKBehaviorPrototype& proto, Callback callback) {
    pg::Module& m = vm_.module;
    const Described d = describe(proto, vm_.types);
    const pg::PrototypeDesc& desc = d.desc;
    if (!ids_free(desc.inputs.size() + desc.outputs.size() + desc.input_params.size() + desc.output_params.size() +
                  desc.local_params.size()))
        return CKERR_INVALIDOPERATION;
    const CKGUID guid = proto.GetGuid();
    const Declared* declared = prototype(guid);
    const pg::PrototypeId import =
        m.add_prototype({guid.d1, guid.d2}, declared ? declared->declaration->GetVersion() : 0x10000u);

    // InitFromPrototype appends to the block's lists.
    const pg::Behavior& b = *m.behavior(block);
    const std::size_t in0 = b.inputs.size(), out0 = b.outputs.size(), pin0 = b.input_params.size(),
                      pout0 = b.output_params.size(), loc0 = b.local_params.size();
    {
        pg::Batch batch(m);  // one version increase of the root for all of it
        if (!pg::init_from_prototype(m, block, import, desc))
            return CKERR_INVALIDOBJECT;
        // CreateInput, CreateOutput, CreateInputParameter, CreateOutputParameter
        // and CreateLocalParameter each create an object (CKContext::CreateObject),
        // which takes its CK_ID as it is constructed.
        const auto add_from = [this](const auto& list, std::size_t first) {
            for (std::size_t i = first; i < list.size(); ++i)
                add_object(list[i]);
        };
        add_from(b.inputs, in0);
        add_from(b.outputs, out0);
        add_from(b.input_params, pin0);
        add_from(b.output_params, pout0);
        add_from(b.local_params, loc0);
    }
    vm_.store.sync(m, [this](pg::ParamId, const pg::Param& p) { return vm_.types.initial_value(p.type); });
    sync();
    callbacks_[import.index] = callback;

    for (std::size_t i = 0; i < d.outputs.size(); ++i) {
        if (desc.output_params[i].type == pg::Guid{} && d.outputs[i]->DefaultValueString)
            continue;  // no type: the text default writes nothing (write_default)
        if (const CKERROR e = write_default(param(b.output_params[pout0 + i]), *d.outputs[i]); e != CK_OK)
            return e;
    }
    for (std::size_t i = 0; i < d.locals.size(); ++i)
        if (const CKERROR e = write_default(param(b.local_params[loc0 + i]), *d.locals[i]); e != CK_OK)
            return e;
    return CK_OK;
}

// CKBehavior.cpp InitFctPtrFromGuid, then InitFctPtrFromPrototype. The
// import is the prototype's GUID with its declaration's version, as in
// InitFromPrototype.
CKERROR Context::init_fct_ptr(pg::BehaviorId block, CKBehaviorPrototype& proto, Callback callback) {
    pg::Module& m = vm_.module;
    const pg::PrototypeDesc desc = describe(proto, vm_.types).desc;
    const CKGUID guid = proto.GetGuid();
    const Declared* declared = prototype(guid);
    const pg::PrototypeId import =
        m.add_prototype({guid.d1, guid.d2}, declared ? declared->declaration->GetVersion() : 0x10000u);
    if (!pg::init_fct_ptr_from_guid(m, block, import, desc))
        return CKERR_INVALIDOBJECT;
    callbacks_[import.index] = callback;
    return CK_OK;
}

std::optional<CKDWORD> Context::callback_mask(pg::PrototypeId import) const {
    const auto it = callbacks_.find(import.index);
    return it == callbacks_.end() ? std::nullopt : std::optional<CKDWORD>(it->second.mask);
}

// The prototype's function of the block's GUID (what CKDiagOracle calls
// "proto") is named by the block's binding when that has the block's GUID,
// else by the block's prototype import; the KernelRegistry finds it there.
pg::Kernel Context::kernel_for(pg::BehaviorId block, CKBEHAVIORFCT function) {
    const pg::Module& m = vm_.module;
    const pg::Behavior* b = m.behavior(block);
    if (!b || !function)
        return {};
    const NamedFunction* named = nullptr;
    if (const pg::Prototype* p = m.prototype(b->prototype)) {
        const Declared* d = prototype(CKGUID(p->guid.d1, p->guid.d2));
        named = d ? named_function(*d->block, function) : nullptr;
        if (d && d->prototype->GetFunction() == function) {
            const pg::Prototype* bound = m.prototype(b->binding);
            return {bound && bound->guid == p->guid ? b->binding : b->prototype, 0};
        }
    }
    for (const auto& [host, f] : hosts_)
        if (f == function)
            return {{}, host};
    const std::uint32_t host = ++vm_.last_host;
    hosts_[host] = function;
    vm_.kernels.add_host(host, kernel(function));
    if (named)
        vm_.kernels.name_host(host, named->name);
    return {{}, host};
}

CKBEHAVIORFCT Context::function_of(pg::Kernel k) const {
    if (k.host != 0) {
        const auto it = hosts_.find(k.host);
        return it == hosts_.end() ? nullptr : it->second;
    }
    const pg::Prototype* p = vm_.module.prototype(k.prototype);
    const Declared* d = p ? prototype(CKGUID(p->guid.d1, p->guid.d2)) : nullptr;
    return d ? d->prototype->GetFunction() : nullptr;
}

CKBEHAVIORCALLBACKFCT Context::callback_of(pg::Kernel k) const {
    const pg::Prototype* p = k.host == 0 ? vm_.module.prototype(k.prototype) : nullptr;
    const Declared* d = p ? prototype(CKGUID(p->guid.d1, p->guid.d2)) : nullptr;
    return d ? d->prototype->GetBehaviorCallbackFct() : nullptr;
}

// CKBehavior.cpp CallCallbackFunction: the message's bit in CK's table (a
// message past it, or an unused slot, reaches no callback).
int Context::call_callback(pg::BehaviorId block, CKDWORD message) {
    static constexpr CKDWORD MessageFlags[CKM_MAX_BEHAVIOR_CALLBACKS] = {
        0,
        CKCB_BEHAVIORPRESAVE,
        CKCB_BEHAVIORDELETE,
        CKCB_BEHAVIORATTACH,
        CKCB_BEHAVIORDETACH,
        CKCB_BEHAVIORPAUSE,
        CKCB_BEHAVIORRESUME,
        CKCB_BEHAVIORCREATE,
        0,
        CKCB_BEHAVIORRESET,
        CKCB_BEHAVIORPOSTSAVE,
        CKCB_BEHAVIORLOAD,
        CKCB_BEHAVIOREDITED,
        CKCB_BEHAVIORSETTINGSEDITED,
        CKCB_BEHAVIORREADSTATE,
        CKCB_BEHAVIORNEWSCENE,
        CKCB_BEHAVIORACTIVATESCRIPT,
        CKCB_BEHAVIORDEACTIVATESCRIPT,
        CKCB_BEHAVIORRESETINBREAKPOINT,
    };
    const pg::Behavior* b = vm_.module.behavior(block);
    if (message >= CKM_MAX_BEHAVIOR_CALLBACKS || !b || b->kind != pg::BehaviorKind::Function)
        return CK_OK;
    const CKBEHAVIORCALLBACKFCT callback = callback_of(b->callback);
    const auto bound = callbacks_.find(b->binding.index);
    CKBehavior* handle = behavior(block);
    if (!callback || !handle || bound == callbacks_.end() || !vm_.module.prototype(b->binding) ||
        !(MessageFlags[message] & bound->second.mask))
        return CK_OK;
    m_BehaviorContext.CallbackArg = bound->second.arg;
    m_BehaviorContext.CallbackMessage = message;
    m_BehaviorContext.Behavior = handle;
    return callback(m_BehaviorContext);
}

void Context::set_param_in_type(pg::ParamInId in, CKParameterType type, bool update_source, CKSTRING new_name) {
    const CKParameterTypeDesc* d = parameters_->GetParameterTypeDescription(type);
    const pg::Guid guid = d ? pg::Guid{d->Guid.d1, d->Guid.d2} : pg::Guid{};
    state::set_param_in_type(vm_.module, vm_.store, vm_.types, in, guid, update_source,
                             new_name ? std::optional<std::string_view>(new_name) : std::nullopt);
    vm_.store.sync(vm_.module);
    sync();
}

// CKParameter::SetType on a parameter entry (state::set_param_type), then
// Store::sync and the field rule.
void Context::set_param_type(pg::ParamId p, CKParameterType type) {
    const CKParameterTypeDesc* d = parameters_->GetParameterTypeDescription(type);
    if (!d)
        return;  // CK returns at once for an unknown type
    state::set_param_type(vm_.module, vm_.store, vm_.types, p, pg::Guid{d->Guid.d1, d->Guid.d2});
    vm_.store.sync(vm_.module);
    sync();
}

// CKObject::SetName on an entry (program::set_name), then the field rule.
void Context::set_name(pg::Ref entry, CKSTRING name, bool shared) {
    pg::set_name(vm_.module, entry, name ? std::optional<std::string_view>(name) : std::nullopt, shared);
    sync();
}

// The world handle class of a CK class (graph-bytecode.md 8.6): it decides a
// handle's C++ class for its whole life, and a block casts the handle to its
// class, so a class gets a handle only where that class's virtual functions
// are all there. CK3dEntity and CK3dObject (which adds none): EntityHandle.
// CKGroup and CKDataArray (no class derives from them): their handles. Any
// other class below CKBeObject and outside CKRenderObject: the plain
// WorldObjectHandle. Every other class (CK2dEntity, the classes below
// CK3dEntity that add virtual functions, classes outside CKBeObject): none.
Context::HandleClass Context::handle_class(const pg::ClassHierarchy& classes, std::uint32_t cid) {
    if (cid == CKCID_3DENTITY || cid == CKCID_3DOBJECT)
        return HandleClass::Entity;
    if (cid == CKCID_GROUP)
        return HandleClass::Group;
    if (cid == CKCID_DATAARRAY)
        return HandleClass::Array;
    if (classes.is_child_of(cid, CKCID_BEOBJECT) && !classes.is_child_of(cid, CKCID_RENDEROBJECT))
        return HandleClass::Plain;
    return HandleClass::None;
}

void write_world_fields(CKObject& h, const state::ObjectRow& row) {
    h.m_Name = row.name ? const_cast<char*>(row.name->c_str()) : nullptr;
    h.m_ObjectFlags = row.object_flags & (CK_OBJECT_VISIBLE | CK_OBJECT_HIERACHICALHIDE);
}

CKObject* Context::object(CK_ID id) {
    if (id == 0)
        return nullptr;
    const auto row = vm_.objects.find(id);
    if (row == vm_.objects.end())
        return world_object(id);
    if (CKObject* h = handle(row->second.entry))
        return h;
    // CK gives the object (an IO, a link); NULL would say it does not exist.
    const std::string what = "CKContext::GetObject: no handle for the entry of CK_ID " + std::to_string(id);
    fatal(what.c_str());
}

CKBeObject* Context::world_object(CK_ID id) {
    if (id == 0 || vm_.objects.count(id))
        return nullptr;
    const state::World& world = vm_.store.world();
    const state::ObjectRow* row = world.object(id);
    if (row && !row->exists)
        return nullptr;
    // Checked at every call, not only when the handle is made: a handle made
    // while the world area was empty stays, and the rule is the world area's
    // now.
    if (!row && !world.empty()) {
        const std::string what = "CK_ID " + std::to_string(id) + " has no world record";
        fatal(what.c_str());
    }
    // Without a row (an H9 owner) the plain handle. A handle stays the class
    // it was made as: a row asking for another one later is fatal.
    const HandleClass kind = row ? handle_class(vm_.module.classes(), row->class_id) : HandleClass::Plain;
    WorldHandleSlot& slot = world_[id];
    if (kind == HandleClass::None || (slot.object && slot.kind != kind)) {
        const std::string what = std::string(kind == HandleClass::None ? "no handle class" : "another handle class") +
                                 " for class " + std::to_string(row->class_id) + " of CK_ID " + std::to_string(id);
        fatal(what.c_str());
    }
    if (!slot.object) {
        slot.kind = kind;
        switch (kind) {
        case HandleClass::Entity: slot.object = std::make_unique<EntityHandle>(this, id); break;
        case HandleClass::Group: slot.object = std::make_unique<GroupHandle>(this, id); break;
        case HandleClass::Array: slot.object = std::make_unique<ArrayHandle>(this, id); break;
        default: slot.object = std::make_unique<WorldObjectHandle>(this, id); break;
        }
        if (row)
            write_world_fields(*slot.object, *row);
    }
    return slot.object.get();
}

void Context::set_last_frame_messages(CK_ID owner, std::span<const CKMessageType> types) {
    CKBeObject* o = world_object(owner);
    if (!o)
        return;
    const auto deliver = [&](auto* handle) { handle->set_last_frame_messages(types.data(), types.size()); };
    switch (world_[owner].kind) {
    case HandleClass::Entity: deliver(static_cast<EntityHandle*>(o)); break;
    case HandleClass::Group: deliver(static_cast<GroupHandle*>(o)); break;
    case HandleClass::Array: deliver(static_cast<ArrayHandle*>(o)); break;
    default: deliver(static_cast<WorldObjectHandle*>(o)); break;
    }
}

// The object table's row of an entry, when the row holds this very entry.
vm::Object* Context::row_of(pg::Ref entry) {
    const std::optional<Common> c = common_of(vm_.module, entry);
    const auto row = c ? vm_.objects.find(c->object_id) : vm_.objects.end();
    return row != vm_.objects.end() && row->second.entry == entry ? &row->second : nullptr;
}

CKObject* Context::existing(pg::Ref entry) {
    vm::Object* row = row_of(entry);
    return row ? static_cast<CKObject*>(row->handle.get()) : nullptr;
}

CKObject* Context::handle(pg::Ref entry) {
    vm::Object* row = row_of(entry);
    if (!row)
        return nullptr;
    if (!row->handle) {
        // Owned as a CKObject (its destructor is virtual), so that the row's
        // pointer is the CKObject a handle's own address gives (entry_of).
        // The row holds it before its fields are written, so that a pointer
        // back to it (a shared chain through itself) finds it.
        std::shared_ptr<CKObject> made(make_handle(*this, vm_.module, entry));
        if (!made)
            return nullptr;
        row->handle = made;
        write_fields(entry, *made);
    }
    return static_cast<CKObject*>(row->handle.get());
}

CKBehavior* Context::behavior(pg::BehaviorId entry) {
    return vm_.module.behavior(entry) ? static_cast<CKBehavior*>(handle(entry)) : nullptr;
}

CKParameterIn* Context::param_in(pg::ParamInId entry) {
    return vm_.module.param_in(entry) ? static_cast<CKParameterIn*>(handle(entry)) : nullptr;
}

CKParameter* Context::param(pg::ParamId entry) {
    return vm_.module.param(entry) ? static_cast<CKParameter*>(handle(entry)) : nullptr;
}

// The field rule (head comment of context.hpp). An owner is a behaviour or
// an operation (an operation's parameters point at its OperationHandle).
// m_ParamType is the parameter manager's record of the type, NULL for an
// unregistered one (CKParameter's and CKParameterIn's constructors take it
// from GetParameterTypeDescription).
void Context::write_fields(pg::Ref entry, CKObject& h) {
    const pg::Module& m = vm_.module;
    const std::optional<Common> found = common_of(m, entry);
    if (!found)
        return;  // the entry is gone: check_fields reports it
    const Common& c = *found;
    h.m_ID = c.object_id;
    h.m_ObjectFlags = handle_flags(c.object_flags);
    if (!same_name(h.m_Name, *c.name)) {
        CKDeletePointer(h.m_Name);
        h.m_Name = CKStrdup(*c.name ? (*c.name)->c_str() : nullptr);
    }
    const auto type_of = [this](pg::Guid t) {
        return parameters_->GetParameterTypeDescription(CKGUID(t.d1, t.d2));
    };
    if (const pg::ParamIn* p = m.param_in(m.as_param_in(entry))) {
        auto& in = static_cast<ParamInHandle&>(h);
        in.owner() = handle(p->owner);
        in.type() = type_of(p->type);
        if (p->is_shared())
            in.in_shared() = param_in(m.as_param_in(p->source));
        else
            in.out_source() = param(m.as_param(p->source));
    } else if (const pg::Param* q = m.param(m.as_param(entry))) {
        CKObject* owner = handle(q->owner);
        CKParameterTypeDesc* type = type_of(q->type);
        if (q->cls == pg::ParamClass::Out) {
            static_cast<ParamOutHandle&>(h).owner() = owner;
            static_cast<ParamOutHandle&>(h).type() = type;
        } else {
            static_cast<ParamLocalHandle&>(h).owner() = owner;
            static_cast<ParamLocalHandle&>(h).type() = type;
        }
    } else if (const pg::Operation* o = m.operation(m.as_operation(entry))) {
        auto& op = static_cast<OperationHandle&>(h);
        op.in1() = param_in(o->in1);
        op.in2() = param_in(o->in2);
        const pg::Param* out = m.param(o->out);
        op.out() = out && out->cls == pg::ParamClass::Out ? static_cast<CKParameterOut*>(param(o->out)) : nullptr;
        op.SetOwner(behavior(o->owner));
        op.guid() = CKGUID(o->operation.d1, o->operation.d2);
    }
}

// CKParameterManager.cpp RegisterOperationType: a name that is NULL or empty
// is refused; a name or a GUID registered already gives its code (the name is
// looked up first); else the next code. Nothing is unregistered, so no slot
// is free for reuse.
CKOperationType Context::add_operation_type(CKGUID operation, CKSTRING name) {
    if (!name || !*name)
        return -1;
    for (std::size_t i = 0; i < operation_types_.size(); ++i)
        if (operation_types_[i].name == name)
            return static_cast<CKOperationType>(i);
    for (std::size_t i = 0; i < operation_types_.size(); ++i)
        if (operation_types_[i].guid == operation)
            return static_cast<CKOperationType>(i);
    operation_types_.push_back({operation, std::string(name).substr(0, 29)});  // OperationCell::Name[30]
    return static_cast<CKOperationType>(operation_types_.size() - 1);
}

// CKParameterManager.cpp RegisterOperationFunction: refused for an operation
// type not registered. The function runs as CKParameterOperation::DoOperation
// calls it, with the context and the handles of the operation's parameters
// (NULL for a missing one).
CKERROR Context::add_operation_function(CKGUID operation, CKGUID res, CKGUID p1, CKGUID p2,
                                        CK_PARAMETEROPERATION fn) {
    if (std::none_of(operation_types_.begin(), operation_types_.end(),
                     [&operation](const OperationType& t) { return t.guid == operation; }))
        return CKERR_INVALIDOPERATION;
    const auto guid = [](CKGUID g) { return pg::Guid{g.d1, g.d2}; };
    const std::uint32_t number = vm_.types.add_operation(
        guid(operation), guid(res), guid(p1), guid(p2),
        [this, fn](value::Values&, pg::ParamId out, pg::ParamInId in1, pg::ParamInId in2) {
            const pg::Param* o = vm_.module.param(out);
            CKParameterOut* res_handle =
                o && o->cls == pg::ParamClass::Out ? static_cast<CKParameterOut*>(param(out)) : nullptr;
            fn(this, res_handle, param_in(in1), param_in(in2));
        });
    operations_[number] = fn;
    return CK_OK;
}

CK_PARAMETEROPERATION Context::operation_of(std::uint32_t number) const {
    const auto it = operations_.find(number);
    return it == operations_.end() ? nullptr : it->second;
}

void Context::sync() {
    for (auto& [id, row] : vm_.objects)
        if (row.handle)
            write_fields(row.entry, *static_cast<CKObject*>(row.handle.get()));
    for (auto& [id, slot] : world_)
        if (const state::ObjectRow* row = vm_.store.world().object(id))
            write_world_fields(*slot.object, *row);
}

// What write_fields would write, against what the handle holds; pointer
// fields name existing handles only (nothing is made here). Empty when the
// handle agrees.
std::string Context::differs(pg::Ref entry, CKObject& h) {
    const pg::Module& m = vm_.module;
    const std::optional<Common> c = common_of(m, entry);
    if (!c)
        return "its entry is gone";
    if (h.GetClassID() != class_of(m, entry))
        return "class " + std::to_string(h.GetClassID());
    if (h.m_ID != c->object_id)
        return "m_ID " + std::to_string(h.m_ID);
    if (h.m_Context != this)
        return "m_Context";
    if (h.m_ObjectFlags != handle_flags(c->object_flags))
        return "m_ObjectFlags " + std::to_string(h.m_ObjectFlags);
    if (!same_name(h.m_Name, *c->name))
        return "m_Name";
    const auto type_of = [this](pg::Guid t) {
        return parameters_->GetParameterTypeDescription(CKGUID(t.d1, t.d2));
    };
    if (const pg::ParamIn* p = m.param_in(m.as_param_in(entry))) {
        auto& in = static_cast<ParamInHandle&>(h);
        if (in.owner() != existing(p->owner))
            return "m_Owner";
        if (in.type() != type_of(p->type))
            return "m_ParamType";
        if (in.source() != existing(p->source))
            return p->is_shared() ? "m_InShared" : "m_OutSource";
    } else if (const pg::Param* q = m.param(m.as_param(entry))) {
        CKObject* owner = q->cls == pg::ParamClass::Out ? static_cast<ParamOutHandle&>(h).owner()
                                                         : static_cast<ParamLocalHandle&>(h).owner();
        CKParameterTypeDesc* type = q->cls == pg::ParamClass::Out ? static_cast<ParamOutHandle&>(h).type()
                                                                   : static_cast<ParamLocalHandle&>(h).type();
        if (owner != existing(q->owner))
            return "m_Owner";
        if (type != type_of(q->type))
            return "m_ParamType";
    } else if (const pg::Operation* o = m.operation(m.as_operation(entry))) {
        auto& op = static_cast<OperationHandle&>(h);
        const pg::Param* out = m.param(o->out);
        const CKObject* want_out = out && out->cls == pg::ParamClass::Out ? existing(o->out) : nullptr;
        if (op.in1() != existing(o->in1) || op.in2() != existing(o->in2) || op.out() != want_out)
            return "m_In1, m_In2 or m_Out";
        if (op.GetOwner() != existing(o->owner))
            return "m_Owner";
        if (op.guid() != CKGUID(o->operation.d1, o->operation.d2))
            return "m_OperationGuid";
    }
    return {};
}

void Context::check_one(pg::Ref entry, CKObject& h, FieldCheck& r) {
    ++r.checked;
    const std::string d = differs(entry, h);
    if (!d.empty() && r.differing++ == 0)
        r.first = "CK_ID " + std::to_string(h.m_ID) + ": " + d;
}

Context::FieldCheck Context::check_fields() {
    FieldCheck r;
    for (auto& [id, row] : vm_.objects)
        if (row.handle)
            check_one(row.entry, *static_cast<CKObject*>(row.handle.get()), r);
    return r;
}

Context::FieldCheck Context::check_fields(std::span<const pg::Ref> entries) {
    FieldCheck r;
    for (const pg::Ref e : entries)
        if (CKObject* h = existing(e))
            check_one(e, *h, r);
    return r;
}

std::optional<pg::Ref> Context::entry_of(const CKObject& handle) const {
    const auto row = vm_.objects.find(handle.m_ID);
    if (row == vm_.objects.end() || row->second.handle.get() != static_cast<const void*>(&handle))
        return std::nullopt;
    return row->second.entry;
}

// CKBehavior::ExecuteFunction (CKBehavior.cpp), from the point where the
// block has a function: Behavior is set and not put back, then the function
// is called with the shared context. The statistics counter and the
// profiler are not kept, and an exception or fault in the block is not
// caught (CK on MSVC turns it into CKBR_OK; n1-handles.md, what the round
// does not verify).
interp::KernelFn Context::kernel(CKBEHAVIORFCT function) {
    return [this, function](interp::BlockContext& block) -> std::int32_t {
        CKBehavior* handle = behavior(block.block());
        if (!handle || !function)
            return CKBR_GENERICERROR;
        m_BehaviorContext.Behavior = handle;
        // The frame time is the VM's (Interpreter::set_delta_time), never a
        // clock's: CKBehaviorManager::Execute writes the time manager's
        // delta before its pass, and blocks read it here.
        m_BehaviorContext.DeltaTime = block.delta_time();
        // The TT time manager's fields: the store's, in the manager only
        // for the call (head comment).
        state::TtTime& tt = vm_.store.world().tt_time();
        tt_time_->timing() = tt.timing;
        tt_time_->time() = tt.time;
        const std::int32_t result = function(m_BehaviorContext);
        tt = {tt_time_->timing(), tt_time_->time()};
        return result;
    };
}

Context& context_of(CKContext& context) {
    return static_cast<Context&>(context);
}

state::World& world_of(CKContext* context) {
    return context_of(*context).vm().store.world();
}

void no_record(CK_ID id, const char* family) {
    const std::string what = "CK_ID " + std::to_string(id) + " has no " + family + " record";
    fatal(what.c_str());
}

CK_CLASSID world_class_id(CKContext& context, CK_ID id) {
    const state::ObjectRow* row = context_of(context).vm().store.world().object(id);
    return row && row->class_id != 0 ? static_cast<CK_CLASSID>(row->class_id) : CKCID_BEOBJECT;
}

}  // namespace reck2::ck

// CKContext.cpp GetObject only forwards to CKObjectManager::GetObject, which
// gives NULL only for an object that does not exist; here Context::object.
CKObject* CKContext::GetObject(CK_ID ObjID) {
    return reck2::ck::context_of(*this).object(ObjID);
}
