#include "reck2/ck/context.hpp"

#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>

#include "handles.hpp"
#include "reck2/program/flags.hpp"

// CKContext's own constructor and destructor. reCK2 keeps nothing in the
// header's fields yet: every pointer and number starts at zero, except the
// behaviour context's Context, and the managers come with the steps that
// implement them (n1-handles.md H5 on). The arguments are kept where
// CKContext::CKContext keeps them (CKContext.cpp). The behaviour context is
// filled in the body: its own constructor nulls only four of its fields, and
// value-initialising it would not zero the rest.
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

// CKGlobals.cpp CKCreateContext / CKCloseContext, without the plugin manager
// (CK clamps the render engine to the plugins it has) and the managers' start
// (none exists yet).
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
}

Context::~Context() = default;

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
// an operation; operations have no handle class before H8, so an operation's
// parameters have a NULL m_Owner. m_ParamType is the parameter manager's
// record of the type, NULL for an unregistered one (CKParameter's and
// CKParameterIn's constructors take it from GetParameterTypeDescription).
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
    }
}

void Context::sync() {
    for (auto& [id, row] : vm_.objects)
        if (row.handle)
            write_fields(row.entry, *static_cast<CKObject*>(row.handle.get()));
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
        return function(m_BehaviorContext);
    };
}

Context& context_of(CKContext& context) {
    return static_cast<Context&>(context);
}

}  // namespace reck2::ck
