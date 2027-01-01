// CKBehavior: the members that change what it is made of.
//
// A member that makes an object has the context make it, which gives it its entry, and then lists that entry. A member
// that changes a list of ports, links or children calls Engine::level, so that the record has a place for each again.

#include <vector>

#include "access.hpp"

namespace pg = reck2::program;
namespace bf = reck2::program::behavior_flags;
using reck2::own::Access;
using reck2::own::Engine;
using reck2::own::guid;
using reck2::own::object;

// ---- block or graph

void CKBehavior::UseGraph() {
    pg::use_graph(engine_->scripts.module, id_);
    engine_->level(id_);
    Access::bind(*this, nullptr, nullptr, 0, nullptr);
}

void CKBehavior::UseFunction() {
    pg::use_function(engine_->scripts.module, id_);
    engine_->level(id_);
}

// ---- function, callback and prototype

namespace {

// How the module names a function given to `block`: the one its prototype declares by the import, any other by a
// number of the engine.
template <typename F>
pg::Kernel kernel(Engine& engine, CKBehavior& block, F function, F declared) {
    if (!function)
        return {};
    if (function != declared)
        return {{}, engine.number(reinterpret_cast<Engine::Function>(function))};
    const pg::Module& m = engine.scripts.module;
    const pg::Behavior& b = *m.behavior(Access::id(&block));
    const pg::Prototype* const bound = m.prototype(b.binding);
    return {bound && bound->guid == m.prototype(b.prototype)->guid ? b.binding : b.prototype};
}

// A block's prototype as an import: its GUID with the version its declaration gives it.
pg::PrototypeId import(Engine& engine, CKBehaviorPrototype& proto) {
    CKObjectDeclaration* const declaration = CKGetObjectDeclarationFromGuid(proto.GetGuid());
    return engine.scripts.module.add_prototype(guid(proto.GetGuid()),
                                               declaration ? declaration->GetVersion() : 0x00010000);
}

}  // namespace

void CKBehavior::SetFunction(CKBEHAVIORFCT fct) {
    CKBehaviorPrototype* const proto = GetPrototype();
    if (pg::set_function(engine_->scripts.module, id_,
                         kernel(*engine_, *this, fct, proto ? proto->GetFunction() : nullptr)))
        function_ = fct;
}

void CKBehavior::SetCallbackFunction(CKBEHAVIORCALLBACKFCT fct) {
    CKBehaviorPrototype* const proto = GetPrototype();
    if (pg::set_callback_function(engine_->scripts.module, id_,
                                  kernel(*engine_, *this, fct, proto ? proto->GetBehaviorCallbackFct() : nullptr)))
        callback_ = fct;
}

void CKBehavior::SetPrototypeGuid(CKGUID ckguid) {
    pg::set_prototype_guid(engine_->scripts.module, id_, guid(ckguid));
}

void CKBehavior::SetVersion(CKDWORD version) {
    pg::set_version(engine_->scripts.module, id_, version);
}

CKERROR CKBehavior::InitFctPtrFromPrototype(CKBehaviorPrototype* proto) {
    if (!proto)
        return CKERR_INVALIDPARAMETER;
    if (node_->kind != pg::BehaviorKind::Function)
        return CKERR_INVALIDOBJECT;
    const auto& d = Access::declared(*proto);
    pg::PrototypeDesc desc;
    desc.behavior_flags = static_cast<std::uint32_t>(d.behavior_flags);
    desc.has_function = d.function != nullptr;
    desc.has_callback = d.callback != nullptr;
    pg::init_fct_ptr_from_prototype(engine_->scripts.module, id_, import(*engine_, *proto), desc);
    engine_->scripts.nodes.mark(id_);
    state_->flags |= desc.behavior_flags & reck2::own::RecordFlags & ~reck2::own::RunBits::Flags;
    bits_->set(desc.behavior_flags, true);
    callback_ = d.callback;
    callback_mask_ = d.callback_mask;
    callback_arg_ = d.callback_arg;
    if (d.function)
        function_ = d.function;
    return CK_OK;
}

CKERROR CKBehavior::InitFctPtrFromGuid(CKGUID Guid) {
    CKBehaviorPrototype* const proto = Guid.IsValid() ? CKGetPrototypeFromGuid(Guid) : nullptr;
    if (!proto)
        return CKERR_INVALIDGUID;
    SetPrototypeGuid(Guid);
    return InitFctPtrFromPrototype(proto);
}

CKERROR CKBehavior::InitFromGuid(CKGUID Guid) {
    CKBehaviorPrototype* const proto = Guid.IsValid() ? CKGetPrototypeFromGuid(Guid) : nullptr;
    if (!proto)
        return CKERR_INVALIDGUID;
    return InitFromPrototype(proto);
}

CKERROR CKBehavior::InitFromPrototype(CKBehaviorPrototype* proto) {
    if (!proto)
        return CKERR_INVALIDPARAMETER;
    if (node_->kind != pg::BehaviorKind::Function)
        return CKERR_INVALIDOBJECT;
    pg::Module& m = engine_->scripts.module;
    pg::Batch batch(m);
    SetName(proto->GetName(), TRUE);
    InitFctPtrFromPrototype(proto);
    SetPrototypeGuid(proto->GetGuid());
    SetType(CKBEHAVIORTYPE_BASE);
    SetCompatibleClassID(proto->GetApplyToClassID());
    SetVersion(m.prototype(node_->binding)->version);

    const auto declare_port = [](CKBehaviorIO* io, const CKBEHAVIORIO_DESC& d) {
        if (!io)
            return;
        io->SetName(d.Name, TRUE);
        io->ModifyObjectFlags(d.Flags, CK_OBJECT_IOTYPEMASK & ~d.Flags);
    };
    for (int i = 0; i < proto->GetInputCount(); ++i)
        declare_port(CreateInput(nullptr), *proto->GetInIOList()[i]);
    for (int i = 0; i < proto->GetOutputCount(); ++i)
        declare_port(CreateOutput(nullptr), *proto->GetOutIOList()[i]);

    for (int i = 0; i < proto->GetInParameterCount(); ++i)
        if (const CKPARAMETER_DESC& d = *proto->GetInParameterList()[i];
            CKParameterIn* const in = CreateInputParameter(nullptr, d.Guid))
            in->SetName(d.Name, TRUE);
    const auto declare_parameter = [](CKParameter* p, const CKPARAMETER_DESC& d) {
        if (!p)
            return;
        p->SetName(d.Name, TRUE);
        if (d.DefaultValueString)
            p->SetStringValue(d.DefaultValueString);
        else if (d.DefaultValue)
            p->SetValue(d.DefaultValue, d.DefaultValueSize);
    };
    for (int i = 0; i < proto->GetOutParameterCount(); ++i)
        if (const CKPARAMETER_DESC& d = *proto->GetOutParameterList()[i]; true)
            declare_parameter(CreateOutputParameter(nullptr, d.Guid), d);
    for (int i = 0; i < proto->GetLocalParameterCount(); ++i)
        if (const CKPARAMETER_DESC& d = *proto->GetLocalParameterList()[i]; true)
            declare_parameter(CreateLocalParameter(nullptr, d.Guid), d);
    return CK_OK;
}

// ---- target and class

void CKBehavior::SetCompatibleClassID(CK_CLASSID cid) {
    pg::set_compatible_class_id(engine_->scripts.module, id_, static_cast<std::uint32_t>(cid));
}

CKERROR CKBehavior::UseTarget(CKBOOL Use) {
    pg::Module& m = engine_->scripts.module;
    if (!Use) {
        if (CKParameterIn* const target = GetTargetParameter())
            m_Context->DestroyObject(target, CK_DESTROY_NONOTIFY);
        pg::use_target(m, id_, false, {});
        return CK_OK;
    }
    if (!IsTargetable())
        return CKERR_INVALIDPARAMETER;
    if (IsUsingTarget())
        return CK_OK;
    CKParameterManager* const types = m_Context->GetParameterManager();
    CKParameterIn* const target = m_Context->CreateCKParameterIn(
        const_cast<CKSTRING>("Target"), types->ClassIDToGuid(GetCompatibleClassID()));
    pg::set_target_parameter(m, id_, Access::id(target));
    return CK_OK;
}

void CKBehavior::SetAsTargetable(CKBOOL target) {
    if (!target)
        UseTarget(FALSE);
    pg::set_as_targetable(engine_->scripts.module, id_, target != FALSE);
}

CKParameterIn* CKBehavior::ReplaceTargetParameter(CKParameterIn* targetParam) {
    return object<CKParameterIn>(
        *engine_, pg::replace_target_parameter(engine_->scripts.module, id_, Access::id(targetParam)));
}

CKParameterIn* CKBehavior::RemoveTargetParameter() {
    return object<CKParameterIn>(*engine_, pg::remove_target_parameter(engine_->scripts.module, id_));
}

// ---- owner

void reck2::own::set_owner_object(Engine& engine, pg::BehaviorId b, CK_ID owner, CKObject* object) {
    pg::Module& m = engine.scripts.module;
    if (object) {
        CKParameterManager* const types = object->GetCKContext()->GetParameterManager();
        const CK_CLASSID cid = object->GetClassID();
        m.declare_object(owner, {static_cast<std::uint32_t>(cid),
                                 guid(types->ParameterTypeToGuid(types->ClassIDToType(cid)))});
    }
    pg::Behavior& node = *m.behavior_mut(b);
    if (node.owner_object == owner)
        return;
    node.owner_object = owner;
    m.touch(b);
}

// The block hears of it and may refuse, and so may every block below; then everything is as it was.
CKERROR CKBehavior::SetOwner(CKBeObject* owner, CKBOOL callback) {
    if (!node_->parent)
        engine_->sleepers.order_changed();  // a script comes or goes with it
    CKBeObject* const last = GetOwner();
    if (last == owner)
        return SetSubBehaviorOwner(last, callback);
    pg::Batch batch(engine_->scripts.module);
    const CK_ID last_id = node_->owner_object;
    const auto answer = [this](CKERROR err) {
        if (err == CKBR_LOCKED)
            m_Context->OutputToConsoleExBeep(
                const_cast<CKSTRING>("Cannot add or move behavior, because the behavior is locked."));
        return err;
    };

    if (callback && last)
        if (const CKERROR err = CallCallbackFunction(CKM_BEHAVIORDETACH); err != CK_OK)
            return err;
    set_owner_object(*engine_, id_, owner ? owner->GetID() : 0, owner);
    if (callback && owner)
        if (const CKERROR err = CallCallbackFunction(CKM_BEHAVIORATTACH); err != CK_OK) {
            set_owner_object(*engine_, id_, last_id, last);
            if (last_id)
                CallCallbackFunction(CKM_BEHAVIORATTACH);
            return answer(err);
        }

    for (int i = 0; i < GetLocalParameterCount(); ++i)
        if (CKParameterLocal* const local = GetLocalParameter(i))
            local->SetOwner(this);  // "myself" is another object now

    const CKERROR err = SetSubBehaviorOwner(owner, callback);
    if (err != CK_OK) {
        if (callback && owner)
            CallCallbackFunction(CKM_BEHAVIORDETACH);
        set_owner_object(*engine_, id_, last_id, last);
        if (callback && last)
            CallCallbackFunction(CKM_BEHAVIORATTACH);
        SetSubBehaviorOwner(last, callback);
    }
    return answer(err);
}

CKERROR CKBehavior::SetSubBehaviorOwner(CKBeObject* owner, CKBOOL callback) {
    for (int i = 0; i < GetSubBehaviorCount(); ++i)
        if (CKBehavior* const child = GetSubBehavior(i))
            if (const CKERROR err = child->SetOwner(owner, callback); err != CK_OK)
                return err;
    return CK_OK;
}

// ---- sub-behaviors and links

CKERROR CKBehavior::AddSubBehavior(CKBehavior* cbk) {
    if (node_->kind != pg::BehaviorKind::Graph || !cbk || cbk == this)
        return CKERR_INVALIDPARAMETER;
    CKBeObject* const owner = GetOwner();
    if (!cbk->IsUsingTarget() && owner && !CKIsChildClassOf(owner, cbk->GetCompatibleClassID()))
        return CKERR_INCOMPATIBLECLASSID;

    pg::Module& m = engine_->scripts.module;
    pg::Batch batch(m);
    // The callbacks find the child in its new place, before it is listed there.
    const pg::BehaviorId last_parent = cbk->node_->parent;
    CKBeObject* const last_owner = cbk->GetOwner();
    pg::set_parent(m, cbk->id_, id_);
    if (const CKERROR err = cbk->SetOwner(owner, TRUE); err != CK_OK) {
        pg::set_parent(m, cbk->id_, last_parent);
        cbk->SetOwner(last_owner, TRUE);
        return err;
    }
    pg::list_sub_behavior(m, id_, cbk->id_);
    engine_->level(id_);
    return CK_OK;
}

CKBehavior* CKBehavior::RemoveSubBehavior(CKBehavior* cbk) {
    const pg::BehaviorId child = pg::remove_sub_behavior(engine_->scripts.module, id_, Access::id(cbk));
    engine_->level(id_);
    return object<CKBehavior>(*engine_, child);
}

CKBehavior* CKBehavior::RemoveSubBehavior(int pos) {
    const pg::BehaviorId child =
        pg::remove_sub_behavior(engine_->scripts.module, id_, static_cast<std::size_t>(pos));
    engine_->level(id_);
    return object<CKBehavior>(*engine_, child);
}

void CKBehavior::SetParent(CKBehavior* parent) {
    pg::set_parent(engine_->scripts.module, id_, Access::id(parent));
}

CKERROR CKBehavior::MoveSubBehavior(int src, int dst) {
    const bool moved = pg::move_sub_behavior(engine_->scripts.module, id_, static_cast<std::size_t>(src),
                                             static_cast<std::size_t>(dst));
    engine_->level(id_);
    return moved ? CK_OK : CKERR_INVALIDPARAMETER;
}

CKBOOL CKBehavior::SetSubBehaviorOrder(CKBehavior* const* order, int count) {
    std::vector<pg::BehaviorId> ids;
    for (int i = 0; i < count; ++i)
        ids.push_back(Access::id(order[i]));
    const bool ordered = pg::set_child_order(engine_->scripts.module, id_, ids);
    engine_->level(id_);
    return ordered;
}

void CKBehavior::SetPriority(int priority) {
    pg::set_priority(engine_->scripts.module, id_, priority);
    engine_->level(node_->parent);
    if (CKBeObject* const owner = !GetParent() && (node_->flags & bf::Script) ? GetOwner() : nullptr)
        owner->SortScripts();
    if (!node_->parent)
        engine_->sleepers.order_changed();
}

int CKBehavior::BehaviorPrioritySort(CKObject* o1, CKObject* o2) {
    if (!o1 || !o2)
        return 0;
    return static_cast<CKBehavior*>(o2)->GetPriority() - static_cast<CKBehavior*>(o1)->GetPriority();
}

int CKBehavior::BehaviorPrioritySort(const void* elem1, const void* elem2) {
    return BehaviorPrioritySort(*static_cast<CKObject* const*>(elem1), *static_cast<CKObject* const*>(elem2));
}

CKERROR CKBehavior::AddSubBehaviorLink(CKBehaviorLink* cbkl) {
    if (!cbkl || !pg::add_sub_behavior_link(engine_->scripts.module, id_, Access::id(cbkl)))
        return CKERR_INVALIDPARAMETER;
    engine_->level(id_);
    engine_->scripts.nodes.write(Access::id(cbkl))->wait(false);
    return CK_OK;
}

CKBehaviorLink* CKBehavior::RemoveSubBehaviorLink(CKBehaviorLink* cbkl) {
    const pg::LinkId link = pg::remove_sub_behavior_link(engine_->scripts.module, id_, Access::id(cbkl));
    engine_->level(id_);
    return object<CKBehaviorLink>(*engine_, link);
}

CKBehaviorLink* CKBehavior::RemoveSubBehaviorLink(int pos) {
    const pg::LinkId link =
        pg::remove_sub_behavior_link(engine_->scripts.module, id_, static_cast<std::size_t>(pos));
    engine_->level(id_);
    return object<CKBehaviorLink>(*engine_, link);
}

// ---- parameter operations

CKERROR CKBehavior::AddParameterOperation(CKParameterOperation* op) {
    return op && pg::add_parameter_operation(engine_->scripts.module, id_, Access::id(op)) ? CK_OK
                                                                                          : CKERR_INVALIDPARAMETER;
}

CKParameterOperation* CKBehavior::RemoveParameterOperation(int pos) {
    return object<CKParameterOperation>(
        *engine_, pg::remove_parameter_operation(engine_->scripts.module, id_, static_cast<std::size_t>(pos)));
}

CKParameterOperation* CKBehavior::RemoveParameterOperation(CKParameterOperation* op) {
    return object<CKParameterOperation>(
        *engine_, pg::remove_parameter_operation(engine_->scripts.module, id_, Access::id(op)));
}

// ---- ports

namespace {

CKBehaviorIO* create_port(CKBehavior& b, pg::IoDirection direction, CKSTRING name) {
    CKContext* const context = b.GetCKContext();
    Engine& engine = Access::engine(context);
    auto* const io = static_cast<CKBehaviorIO*>(context->CreateObject(
        CKCID_BEHAVIORIO, name, b.IsDynamic() ? CK_OBJECTCREATION_DYNAMIC : CK_OBJECTCREATION_NONAMECHECK));
    if (io) {
        pg::add_io(engine.scripts.module, Access::id(&b), direction, Access::id(io));
        engine.level(Access::id(&b));
    }
    return io;
}

CKBehaviorIO* remove_port(CKBehavior& b, pg::IoDirection direction, int pos) {
    Engine& engine = Access::engine(b.GetCKContext());
    const pg::IoId io =
        pg::remove_io(engine.scripts.module, Access::id(&b), direction, static_cast<std::size_t>(pos));
    engine.level(Access::id(&b));
    return object<CKBehaviorIO>(engine, io);
}

CKERROR delete_port(CKBehavior& b, pg::IoDirection direction, int pos) {
    CKBehaviorIO* const io = remove_port(b, direction, pos);
    if (!io)
        return CKERR_INVALIDPARAMETER;
    b.GetCKContext()->DestroyObject(io);
    return CK_OK;
}

// Ours, not CK's: a port that is in a list already is refused (NULL, nothing changes), because its place is in one
// record.
CKBehaviorIO* replace_port(CKBehavior& b, pg::IoDirection direction, int pos, CKBehaviorIO* io) {
    Engine& engine = Access::engine(b.GetCKContext());
    if (io && !engine.scripts.nodes.alone(Access::id(io)))
        return nullptr;
    const pg::IoId last = pg::replace_io(engine.scripts.module, Access::id(&b), direction,
                                         static_cast<std::size_t>(pos), Access::id(io));
    engine.level(Access::id(&b));
    return object<CKBehaviorIO>(engine, last);
}

}  // namespace

CKBehaviorIO* CKBehavior::CreateInput(CKSTRING name) { return create_port(*this, pg::IoDirection::In, name); }
CKBehaviorIO* CKBehavior::CreateOutput(CKSTRING name) { return create_port(*this, pg::IoDirection::Out, name); }
int CKBehavior::AddInput(CKSTRING name) { return CreateInput(name) ? GetInputCount() - 1 : -1; }
int CKBehavior::AddOutput(CKSTRING name) { return CreateOutput(name) ? GetOutputCount() - 1 : -1; }
CKBehaviorIO* CKBehavior::RemoveInput(int pos) { return remove_port(*this, pg::IoDirection::In, pos); }
CKBehaviorIO* CKBehavior::RemoveOutput(int pos) { return remove_port(*this, pg::IoDirection::Out, pos); }
CKERROR CKBehavior::DeleteInput(int pos) { return delete_port(*this, pg::IoDirection::In, pos); }
CKERROR CKBehavior::DeleteOutput(int pos) { return delete_port(*this, pg::IoDirection::Out, pos); }
CKBehaviorIO* CKBehavior::ReplaceInput(int pos, CKBehaviorIO* io) {
    return replace_port(*this, pg::IoDirection::In, pos, io);
}
CKBehaviorIO* CKBehavior::ReplaceOutput(int pos, CKBehaviorIO* io) {
    return replace_port(*this, pg::IoDirection::Out, pos, io);
}

// ---- parameters. Export lists one that keeps its owner; the others make the behavior its owner. Those of a dynamic
// behavior are not dynamic, unlike its ports, as in CK.

CKERROR CKBehavior::ExportInputParameter(CKParameterIn* p) {
    return pg::export_input_param(engine_->scripts.module, id_, Access::id(p)) ? CK_OK : CKERR_INVALIDPARAMETER;
}

CKERROR CKBehavior::ExportOutputParameter(CKParameterOut* p) {
    return pg::export_output_param(engine_->scripts.module, id_, Access::id(p)) ? CK_OK : CKERR_INVALIDPARAMETER;
}

void CKBehavior::AddInputParameter(CKParameterIn* in) {
    if (ExportInputParameter(in) == CK_OK)
        in->SetOwner(this);
}

void CKBehavior::AddOutputParameter(CKParameterOut* out) {
    if (ExportOutputParameter(out) == CK_OK)
        out->SetOwner(this);
}

void CKBehavior::AddLocalParameter(CKParameterLocal* loc) {
    if (pg::export_local_param(engine_->scripts.module, id_, Access::id(loc)))
        loc->SetOwner(this);
}

CKParameterIn* CKBehavior::CreateInputParameter(CKSTRING name, CKParameterType type) {
    CKParameterIn* const in = m_Context->CreateCKParameterIn(name, type);
    AddInputParameter(in);
    return in;
}

CKParameterOut* CKBehavior::CreateOutputParameter(CKSTRING name, CKParameterType type) {
    CKParameterOut* const out = m_Context->CreateCKParameterOut(name, type);
    AddOutputParameter(out);
    return out;
}

CKParameterLocal* CKBehavior::CreateLocalParameter(CKSTRING name, CKParameterType type) {
    CKParameterLocal* const local = m_Context->CreateCKParameterLocal(name, type);
    AddLocalParameter(local);
    return local;
}

CKParameterIn* CKBehavior::CreateInputParameter(CKSTRING name, CKGUID guid) {
    return CreateInputParameter(name, m_Context->GetParameterManager()->ParameterGuidToType(guid));
}

CKParameterOut* CKBehavior::CreateOutputParameter(CKSTRING name, CKGUID guid) {
    return CreateOutputParameter(name, m_Context->GetParameterManager()->ParameterGuidToType(guid));
}

CKParameterLocal* CKBehavior::CreateLocalParameter(CKSTRING name, CKGUID guid) {
    return CreateLocalParameter(name, m_Context->GetParameterManager()->ParameterGuidToType(guid));
}

// At a place outside the list the parameter is made and owned, and not listed, as in CK.
CKParameterIn* CKBehavior::InsertInputParameter(int pos, CKSTRING name, CKParameterType type) {
    CKParameterIn* const in = m_Context->CreateCKParameterIn(name, type);
    if (pg::export_input_param_at(engine_->scripts.module, id_, pos, Access::id(in)))
        in->SetOwner(this);
    return in;
}

CKParameterOut* CKBehavior::InsertOutputParameter(int pos, CKSTRING name, CKParameterType type) {
    CKParameterOut* const out = m_Context->CreateCKParameterOut(name, type);
    if (pg::export_output_param_at(engine_->scripts.module, id_, pos, Access::id(out)))
        out->SetOwner(this);
    return out;
}

CKParameterIn* CKBehavior::RemoveInputParameter(int pos) {
    return object<CKParameterIn>(
        *engine_, pg::remove_input_param(engine_->scripts.module, id_, static_cast<std::size_t>(pos)));
}

CKParameterOut* CKBehavior::RemoveOutputParameter(int pos) {
    return object<CKParameterOut>(
        *engine_, pg::remove_output_param(engine_->scripts.module, id_, static_cast<std::size_t>(pos)));
}

CKParameterLocal* CKBehavior::RemoveLocalParameter(int pos) {
    return object<CKParameterLocal>(
        *engine_, pg::remove_local_param(engine_->scripts.module, id_, static_cast<std::size_t>(pos)));
}

CKParameterIn* CKBehavior::ReplaceInputParameter(int pos, CKParameterIn* param) {
    return object<CKParameterIn>(*engine_, pg::replace_input_param(engine_->scripts.module, id_,
                                                                   static_cast<std::size_t>(pos), Access::id(param)));
}

CKParameterOut* CKBehavior::ReplaceOutputParameter(int pos, CKParameterOut* p) {
    return object<CKParameterOut>(*engine_, pg::replace_output_param(engine_->scripts.module, id_,
                                                                     static_cast<std::size_t>(pos), Access::id(p)));
}
