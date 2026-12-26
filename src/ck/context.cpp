#include "reck2/ck/context.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../classes/access.hpp"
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

CKBehaviorManager* CKContext::GetBehaviorManager() {
    return m_BehaviorManager;
}

// There is no level here, and so no scene.
CKScene* CKContext::GetCurrentScene() {
    return nullptr;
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

// The same with a format; nothing to format for, without that callback.
CKERROR CKContext::OutputToConsoleExBeep(CKSTRING format, ...) {
    return OutputToConsole(format, TRUE);
}

CKERROR CKContext::OutputToConsoleEx(CKSTRING format, ...) {
    return OutputToConsole(format, FALSE);
}

// CKGlobals.cpp CKCreateContext / CKCloseContext, with little of the plugin manager (plugins.cpp)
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

// What every entry shares with CKObject.
struct Common {
    std::uint32_t object_id;
    std::uint32_t object_flags;
    const pg::Name* name;
    CK_CLASSID cid;
};

std::optional<Common> common_of(const pg::Module& m, pg::Ref entry) {
    static const pg::Name none;
    const auto of = [](const auto& e, const pg::Name& name, CK_CLASSID cid) {
        return Common{e.object_id, e.object_flags, &name, cid};
    };
    switch (m.kind(entry).value_or(pg::Kind::Prototype)) {
    case pg::Kind::Behavior: {
        const pg::Behavior& b = *m.behavior(m.as_behavior(entry));
        return of(b, b.name, CKCID_BEHAVIOR);
    }
    case pg::Kind::Io: {
        const pg::Io& io = *m.io(m.as_io(entry));
        return of(io, io.name, CKCID_BEHAVIORIO);
    }
    case pg::Kind::Link: return of(*m.link(m.as_link(entry)), none, CKCID_BEHAVIORLINK);
    case pg::Kind::ParamIn: {
        const pg::ParamIn& p = *m.param_in(m.as_param_in(entry));
        return of(p, p.name, CKCID_PARAMETERIN);
    }
    case pg::Kind::Param: {
        const pg::Param& p = *m.param(m.as_param(entry));
        return of(p, p.name, p.cls == pg::ParamClass::Out ? CKCID_PARAMETEROUT : CKCID_PARAMETERLOCAL);
    }
    case pg::Kind::Operation: {
        const pg::Operation& o = *m.operation(m.as_operation(entry));
        return of(o, o.name, CKCID_PARAMETEROPERATION);
    }
    case pg::Kind::Prototype: break;
    }
    return std::nullopt;
}

// The bits of an entry's flag word that CKObject's word has too: not those the classes answer from the entry and the
// state themselves, and not NAMESHARED, because every object here owns a copy of its name.
constexpr CKDWORD CommonFlags =
    ~(pg::object_flags::ParamMask | pg::object_flags::IoMask | pg::object_flags::NameShared);

// The whole flag word of an object. The member of the class, not CKObject's: the function is not virtual.
CKDWORD flags_of(CKObject& o) {
    switch (o.GetClassID()) {
    case CKCID_BEHAVIORIO: return static_cast<CKBehaviorIO&>(o).GetObjectFlags();
    case CKCID_BEHAVIORLINK: return static_cast<CKBehaviorLink&>(o).GetObjectFlags();
    case CKCID_PARAMETERIN: return static_cast<CKParameterIn&>(o).GetObjectFlags();
    case CKCID_PARAMETEROUT:
    case CKCID_PARAMETERLOCAL: return static_cast<CKParameter&>(o).GetObjectFlags();
    default: return o.GetObjectFlags();
    }
}

bool same_name(const char* have, const pg::Name& want) {
    return want ? have && std::strcmp(have, want->c_str()) == 0 : have == nullptr;
}

CKObject* make(CKContext* context, CK_CLASSID cid, CKSTRING name) {
    switch (cid) {
    case CKCID_BEHAVIOR: return new CKBehavior(context, name);
    case CKCID_BEHAVIORIO: return new CKBehaviorIO(context, name);
    case CKCID_BEHAVIORLINK: return new CKBehaviorLink(context, name);
    case CKCID_PARAMETERIN: return new CKParameterIn(context, name, -1);
    case CKCID_PARAMETEROUT: return new CKParameterOut(context, name);
    case CKCID_PARAMETERLOCAL: return new CKParameterLocal(context, name);
    case CKCID_PARAMETEROPERATION: return new CKParameterOperation(context, name);
    default: fatal("CKContext::CreateObject of a class that is no script class");
    }
}

// An operation function the host gave the registry (the replay's playback), as CK's operations call theirs.
void run_registered(CKContext* context, CKParameterOut* out, CKParameterIn* in1, CKParameterIn* in2) {
    vm::Vm& vm = context_of(*context).vm();
    const pg::OperationId operation = vm.module.as_operation(vm.module.param(own::Access::id(out))->owner);
    (*vm.types.operation_function(vm.store.operation(operation)->function))(
        vm.interp.values(), own::Access::id(out), own::Access::id(in1), own::Access::id(in2));
}

}  // namespace

// Scripts run on the VM. The store has beside every countdown the list of the links that wait (CK's m_Links), which a
// member of the classes does not know: what the members touched is looked over before the next script.
class Context::Runner final : public own::ScriptRunner {
public:
    Runner(vm::Vm& vm, CKBehaviorManager& manager) : vm_(vm), manager_(manager) {}

    void prepare() override {
        settle();
        vm_.interp.prepare();
    }
    int run(pg::BehaviorId behavior, float delta) override {
        settle();
        vm_.interp.set_delta_time(delta);
        vm_.interp.set_max_iterations(manager_.GetBehaviorMaxIteration());
        return vm_.interp.execute(behavior);
    }
    void touched(pg::BehaviorId behavior) override {
        vm_.store.look(behavior);
        vm_.store.touch(behavior, behavior);
        touched_.push_back(behavior);
    }

    void settle() {
        for (const pg::BehaviorId b : std::exchange(touched_, {}))
            if (state::BehaviorRecord* const record = vm_.store.behavior(b))
                std::erase_if(record->delayed, [this](pg::LinkId id) {
                    const state::LinkRecord* const link = vm_.store.link(id);
                    return !link || !link->down().waiting;
                });
    }

private:
    vm::Vm& vm_;
    CKBehaviorManager& manager_;
    std::vector<pg::BehaviorId> touched_;
};

Context::Context(WIN_HANDLE window, int render_engine, CKDWORD flags)
    : CKContext(window, render_engine, flags),
      behaviors_(std::make_unique<CKBehaviorManager>(this)),
      vm_(own::Access::engine(*behaviors_).scripts) {
    m_BehaviorManager = behaviors_.get();
    runner_ = std::make_unique<Runner>(vm_, *behaviors_);
    own::Access::engine(*behaviors_).runner = runner_.get();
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
}

Context::~Context() = default;

std::span<const Declared> Context::prototypes() {
    static const std::vector<Declared> all = [] {
        std::vector<Declared> r;
        for (const RealBlock& row : real_blocks())
            if (std::optional<Declared> d = declare(row))
                r.push_back(std::move(*d));
        return r;
    }();
    return all;
}

const Declared* Context::prototype(CKGUID guid) {
    for (const Declared& d : prototypes())
        if (d.declaration->GetGuid() == guid)
            return &d;
    return nullptr;
}

// CKObjectManager::RegisterObject: the CK_ID after the last handed out that no
// row has.
CK_ID Context::take_id() {
    if (given_id_ != 0)
        return given_id_;
    do
        ++vm_.last_object_id;
    while (vm_.objects.contains(vm_.last_object_id));
    return vm_.last_object_id;
}

CKObject* Context::create(CK_CLASSID cid, CKSTRING name, bool dynamic) {
    const std::shared_ptr<CKObject> o(make(this, cid, name));
    vm_.objects[o->GetID()] = {own::Access::entry(o.get()), o};
    if (dynamic) {
        o->ModifyObjectFlags(CK_OBJECT_DYNAMIC, 0);
        pg::set_object_flags(vm_.module, own::Access::entry(o.get()), CK_OBJECT_DYNAMIC, CK_OBJECT_DYNAMIC);
    }
    return o.get();
}

CKERROR Context::destroy(CKObject* object, bool notify) {
    const pg::Ref entry = own::Access::entry(object);
    if (!entry)
        return CKERR_INVALIDPARAMETER;
    const pg::Ref going[] = {entry};
    pg::destroy(vm_.module, going, notify);
    std::erase_if(vm_.objects, [&](const auto& row) { return !vm_.module.kind(row.second.entry); });
    return CK_OK;
}

std::optional<CKDWORD> Context::callback_mask(const pg::Prototype* import) {
    const Declared* d = import ? prototype(own::guid(import->guid)) : nullptr;
    return d ? std::optional<CKDWORD>(own::Access::declared(*d->prototype).callback_mask) : std::nullopt;
}

CKBEHAVIORFCT Context::function_of(pg::Kernel k) const {
    if (k.host != 0)
        return reinterpret_cast<CKBEHAVIORFCT>(own::Access::engine(*behaviors_).function(k.host));
    const pg::Prototype* p = vm_.module.prototype(k.prototype);
    const Declared* d = p ? prototype(own::guid(p->guid)) : nullptr;
    return d ? d->prototype->GetFunction() : nullptr;
}

void Context::register_functions() {
    const own::Engine& engine = own::Access::engine(*behaviors_);
    for (; registered_ < engine.function_count(); ++registered_) {
        const std::uint32_t number = own::Engine::FirstFunction + registered_;
        const auto function = reinterpret_cast<CKBEHAVIORFCT>(engine.function(number));
        vm_.kernels.add_host(number, kernel(function));
        for (const Declared& d : prototypes())
            if (const NamedFunction* named = named_function(*d.block, function))
                vm_.kernels.name_host(number, named->name);
    }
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
    return static_cast<CKObject*>(row->second.handle.get());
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
        given_id_ = id;
        switch (kind) {
        case HandleClass::Entity: slot.object = std::make_unique<EntityHandle>(this, id); break;
        case HandleClass::Group: slot.object = std::make_unique<GroupHandle>(this, id); break;
        case HandleClass::Array: slot.object = std::make_unique<ArrayHandle>(this, id); break;
        default: slot.object = std::make_unique<WorldObjectHandle>(this, id); break;
        }
        given_id_ = 0;
        if (row)
            write_world_fields(*slot.object, *row);
    }
    return slot.object.get();
}

void Context::set_scripts(CK_ID object, std::vector<CK_ID> scripts) {
    scripts_[object] = std::move(scripts);
}

const std::vector<CK_ID>& Context::scripts(CK_ID object) const {
    static const std::vector<CK_ID> none;
    const auto it = scripts_.find(object);
    return it == scripts_.end() ? none : it->second;
}

CKObject* Context::script_object(CK_ID id) const {
    const auto row = vm_.objects.find(id);
    return row == vm_.objects.end() ? nullptr : static_cast<CKObject*>(row->second.handle.get());
}

void Context::activate(pg::BehaviorId script, bool active, bool reset) {
    if (CKBehavior* const b = behavior(script))
        b->Activate(active, reset);
    runner_->settle();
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

CKBehavior* Context::behavior(pg::BehaviorId entry) const {
    return own::object<CKBehavior>(own::Access::engine(*behaviors_), entry);
}

CKParameterIn* Context::param_in(pg::ParamInId entry) const {
    return own::object<CKParameterIn>(own::Access::engine(*behaviors_), entry);
}

CKParameter* Context::param(pg::ParamId entry) const {
    return own::object<CKParameter>(own::Access::engine(*behaviors_), entry);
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
// calls it, with the context and the operation's parameters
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
            CKParameterOut* result =
                o && o->cls == pg::ParamClass::Out ? static_cast<CKParameterOut*>(param(out)) : nullptr;
            fn(this, result, param_in(in1), param_in(in2));
        });
    operations_[number] = fn;
    return CK_OK;
}

CK_PARAMETEROPERATION Context::operation_of(std::uint32_t number) const {
    const auto it = operations_.find(number);
    return it == operations_.end() ? nullptr : it->second;
}

CKSTRING Context::operation_name(CKGUID operation) {
    for (OperationType& t : operation_types_)
        if (t.guid == operation)
            return t.name.data();
    return nullptr;
}

void Context::sync() {
    own::Engine& engine = own::Access::engine(*behaviors_);
    for (auto& [id, row] : vm_.objects) {
        const std::optional<Common> c = row.handle ? std::nullopt : common_of(vm_.module, row.entry);
        if (!c)
            continue;
        engine.adopt(row.entry);
        given_id_ = id;
        row.handle = std::shared_ptr<CKObject>(make(this, c->cid, *c->name ? const_cast<char*>((*c->name)->c_str()) : nullptr));
    }
    given_id_ = 0;
    engine.refresh();
    for (auto& [id, row] : vm_.objects)
        if (row.handle)
            tell(row.entry, *static_cast<CKObject*>(row.handle.get()));
    for (auto& [id, slot] : world_)
        if (const state::ObjectRow* row = vm_.store.world().object(id))
            write_world_fields(*slot.object, *row);
    register_functions();
}

void Context::tell(pg::Ref entry, CKObject& o) {
    const pg::Module& m = vm_.module;
    const std::optional<Common> c = common_of(m, entry);
    if (!c)
        return;  // the entry is gone: check_fields reports it
    o.m_ObjectFlags = (o.m_ObjectFlags & ~CommonFlags) | (c->object_flags & CommonFlags);
    if (!same_name(o.m_Name, *c->name)) {
        CKDeletePointer(o.m_Name);
        o.m_Name = CKStrdup(*c->name ? const_cast<char*>((*c->name)->c_str()) : nullptr);
    }
    if (const pg::Behavior* b = m.behavior(m.as_behavior(entry))) {
        const pg::Prototype* named = m.prototype(b->callback.prototype);
        const Declared* d = named ? prototype(own::guid(named->guid)) : nullptr;
        const auto* declared = d ? &own::Access::declared(*d->prototype) : nullptr;
        own::Access::bind(static_cast<CKBehavior&>(o), function_of(b->function),
                          declared ? declared->callback : nullptr, declared ? declared->callback_mask : 0,
                          declared ? declared->callback_arg : nullptr);
    } else if (const pg::OperationId id = m.as_operation(entry); m.operation(id)) {
        // 0: nobody but the class bound it.
        const state::OperationState* s = vm_.store.operation(id);
        if (s && s->function != 0) {
            const CK_PARAMETEROPERATION function = operation_of(s->function);
            own::Access::bind(static_cast<CKParameterOperation&>(o), function ? function : run_registered,
                              s->swapped);
        }
    }
}

// What the object says against its entry. Empty when they agree.
std::string Context::differs(pg::Ref entry, CKObject& o) const {
    const pg::Module& m = vm_.module;
    const std::optional<Common> c = common_of(m, entry);
    if (!c)
        return "its entry is gone";
    if (own::Access::entry(&o) != entry || own::Access::engine(*behaviors_).object(entry) != &o)
        return "another entry";
    if (o.GetClassID() != c->cid)
        return "class " + std::to_string(o.GetClassID());
    if (o.GetID() != c->object_id)
        return "CK_ID in the module " + std::to_string(c->object_id);
    if (!same_name(o.GetName(), *c->name))
        return "name";
    const std::uint32_t program = pg::object_flags::program_mask(*m.kind(entry)) & ~pg::object_flags::NameShared;
    if ((flags_of(o) & program) != (c->object_flags & program))
        return "flags " + std::to_string(flags_of(o)) + ", in the module " + std::to_string(c->object_flags);
    if (!own::Access::placed(own::Access::engine(*behaviors_).scripts.nodes, entry, o))
        return "the place of its state";
    const auto known = [this](pg::Guid t) { return own::guid(vm_.types.reported(t)); };
    if (const pg::ParamIn* p = m.param_in(m.as_param_in(entry)))
        return static_cast<CKParameterIn&>(o).GetGUID() == known(p->type) ? "" : "type";
    if (const pg::Param* p = m.param(m.as_param(entry)))
        return static_cast<CKParameter&>(o).GetGUID() == known(p->type) ? "" : "type";
    return {};
}

void Context::check_one(pg::Ref entry, CKObject& o, FieldCheck& r) const {
    ++r.checked;
    const std::string d = differs(entry, o);
    if (!d.empty() && r.differing++ == 0)
        r.first = "CK_ID " + std::to_string(o.GetID()) + ": " + d;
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
        if (CKObject* o = own::Access::engine(*behaviors_).object(e))
            check_one(e, *o, r);
    return r;
}

std::optional<pg::Ref> Context::entry_of(CKObject& object) const {
    const pg::Ref entry = own::Access::entry(&object);
    return entry ? std::optional<pg::Ref>(entry) : std::nullopt;
}

// CKBehavior::ExecuteFunction (CKBehavior.cpp), from the point where the
// block has a function: Behavior is set and not put back, then the function
// is called with the shared context. The statistics counter and the
// profiler are not kept, and an exception or fault in the block is not
// caught (CK on MSVC turns it into CKBR_OK; n1-handles.md, what the round
// does not verify).
interp::KernelFn Context::kernel(std::function<int(const CKBehaviorContext&)> function) {
    return [this, function = std::move(function)](interp::BlockContext& block) -> std::int32_t {
        CKBehavior* self = behavior(block.block());
        if (!self || !function)
            return CKBR_GENERICERROR;
        m_BehaviorContext.Behavior = self;
        CKBehavior* const around = std::exchange(behaviors_->m_CurrentBehavior, self);
        // The frame time is the VM's (Interpreter::set_delta_time), never a
        // clock's: CKBehaviorManager::Execute writes the time manager's
        // delta before its pass, and blocks read it here.
        m_BehaviorContext.DeltaTime = block.delta_time();
        // The TT time manager's fields: the store's, in the manager only
        // for the call (head comment).
        state::TtTime& tt = vm_.store.world().tt_time();
        tt_time_->timing() = tt.timing;
        tt_time_->time() = tt.time;
        const std::uint64_t edits = vm_.module.edits();
        const std::int32_t result = function(m_BehaviorContext);
        behaviors_->m_CurrentBehavior = around;
        tt = {tt_time_->timing(), tt_time_->time()};
        // What the block changed of the program goes to the interpreter's
        // records, and a function it gave itself gets a kernel.
        if (vm_.module.edits() != edits) {
            vm_.store.sync(vm_.module);
            register_functions();
        }
        return result;
    };
}

std::vector<CK_ID>& Context::objects_of(CK_CLASSID cid) {
    std::vector<CK_ID>& list = class_lists_[cid];
    list.clear();
    for (const auto& [id, row] : vm_.objects)
        if (row.handle && static_cast<CKObject*>(row.handle.get())->GetClassID() == cid)
            list.push_back(id);
    for (const auto& [id, slot] : world_)
        if (slot.object->GetClassID() == cid)
            list.push_back(id);
    std::ranges::sort(list);
    return list;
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

int CKContext::GetObjectsCountByClassID(CK_CLASSID cid) {
    return static_cast<int>(reck2::ck::context_of(*this).objects_of(cid).size());
}

CK_ID* CKContext::GetObjectsListByClassID(CK_CLASSID cid) {
    return reck2::ck::context_of(*this).objects_of(cid).data();
}

// The stand-in tells no lifetimes apart.
CKObjectHandle CKContext::GetObjectHandle(CK_ID Id) {
    return GetObject(Id) ? CKObjectHandle{Id, 1} : CKObjectHandle{};
}

CKObject* CKContext::GetObjectByHandle(const CKObjectHandle& Handle) {
    return Handle.Lifetime ? GetObject(Handle.Id) : nullptr;
}

CKObject* CKContext::CreateObject(CK_CLASSID cid, CKSTRING Name, CK_OBJECTCREATION_OPTIONS Options, CK_CREATIONMODE*) {
    return reck2::ck::context_of(*this).create(cid, Name, (Options & CK_OBJECTCREATION_DYNAMIC) != 0);
}

CKERROR CKContext::DestroyObject(CKObject* obj, CKDWORD Flags, CKDependencies*) {
    return reck2::ck::context_of(*this).destroy(obj, !(Flags & CK_DESTROY_NONOTIFY));
}

// CKContext.cpp: an input or a local of a type the manager does not know is
// not made; an output is, without a type.
CKParameterIn* CKContext::CreateCKParameterIn(CKSTRING Name, CKParameterType type, CKBOOL Dynamic) {
    if (!m_ParameterManager->GetParameterTypeDescription(type))
        return nullptr;
    auto* p = static_cast<CKParameterIn*>(reck2::ck::context_of(*this).create(CKCID_PARAMETERIN, Name, Dynamic));
    p->SetType(type);
    return p;
}

CKParameterOut* CKContext::CreateCKParameterOut(CKSTRING Name, CKParameterType type, CKBOOL Dynamic) {
    auto* p = static_cast<CKParameterOut*>(reck2::ck::context_of(*this).create(CKCID_PARAMETEROUT, Name, Dynamic));
    p->SetType(type);
    return p;
}

CKParameterLocal* CKContext::CreateCKParameterLocal(CKSTRING Name, CKParameterType type, CKBOOL Dynamic) {
    if (!m_ParameterManager->GetParameterTypeDescription(type))
        return nullptr;
    auto* p = static_cast<CKParameterLocal*>(reck2::ck::context_of(*this).create(CKCID_PARAMETERLOCAL, Name, Dynamic));
    p->SetType(type);
    return p;
}

CKParameterIn* CKContext::CreateCKParameterIn(CKSTRING Name, CKGUID guid, CKBOOL Dynamic) {
    return CreateCKParameterIn(Name, m_ParameterManager->ParameterGuidToType(guid), Dynamic);
}

CKParameterOut* CKContext::CreateCKParameterOut(CKSTRING Name, CKGUID guid, CKBOOL Dynamic) {
    return CreateCKParameterOut(Name, m_ParameterManager->ParameterGuidToType(guid), Dynamic);
}

CKBehaviorPrototype* CKGetPrototypeFromGuid(CKGUID guid) {
    const reck2::ck::Declared* d = reck2::ck::Context::prototype(guid);
    return d ? d->prototype.get() : nullptr;
}

CKObjectDeclaration* CKGetObjectDeclarationFromGuid(CKGUID guid) {
    const reck2::ck::Declared* d = reck2::ck::Context::prototype(guid);
    return d ? d->declaration.get() : nullptr;
}
