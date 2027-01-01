// CKBehavior: what a behavior is and holds, and its callbacks. Execute is in frame.cpp, the edits of its structure are
// in behavior_edit.cpp.

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "access.hpp"
#include "reck2/own/block_link.hpp"
#include "reck2/own/record.hpp"

namespace pg = reck2::program;
namespace bf = reck2::program::behavior_flags;
using reck2::own::Access;
using reck2::own::at;
using reck2::own::guid;
using reck2::own::listed;
using reck2::own::object;
using reck2::own::position;

CK_CLASSID CKBehavior::m_ClassID = CKCID_BEHAVIOR;

CKBehavior::CKBehavior(CKContext* Context, CKSTRING name)
    : CKSceneObject(Context, name), engine_(&Access::engine(Context)) {
    pg::Module& m = engine_->scripts.module;
    id_ = m.as_behavior(engine_->take(pg::Kind::Behavior));
    if (!id_)
        id_ = m.new_behavior(reck2::own::view(name));
    node_ = m.behavior(id_);
    if (engine_->hold(id_, *this))
        engine_->level(id_);  // an entry made before its object may have ports already
}

CKBehavior::~CKBehavior() {
    delete interface_chunk_;
    engine_->release(id_, *this);
}

CK_CLASSID CKBehavior::GetClassID() {
    return m_ClassID;
}

// ---- type and flags

void Access::set_flags(CKBehavior& b, CKDWORD flags) {
    if ((flags ^ b.bits_->flags()) & RunBits::Flags)
        b.engine_->touched(b.id_);
    constexpr std::uint32_t Here = reck2::own::RecordFlags & ~RunBits::Flags;
    if ((flags ^ static_cast<CKDWORD>(b.state_->flags)) & Here)
        b.engine_->sleepers.wake(b.id_);
    if (flags & (bf::ActivateNextFrame | bf::DeactivateNextFrame))
        b.engine_->sleepers.ask();
    // The reference interpreter keeps bits of its own in the word.
    reck2::state::write(&b.state_->flags, (b.state_->flags & ~Here) | (flags & Here));
    b.bits_->set_active((flags & bf::Active) != 0);
    b.bits_->set_waiting((flags & bf::WaitsForMessage) != 0);
    pg::set_flags(b.engine_->scripts.module, b.id_, flags & bf::ProgramMask);
}

CK_BEHAVIOR_TYPE CKBehavior::GetType() {
    if (node_->flags & bf::Script)
        return CKBEHAVIORTYPE_SCRIPT;
    return node_->flags & bf::BuildingBlock ? CKBEHAVIORTYPE_BASE : CKBEHAVIORTYPE_BEHAVIOR;
}

void CKBehavior::SetType(CK_BEHAVIOR_TYPE type) {
    pg::Module& m = engine_->scripts.module;
    switch (type) {
    case CKBEHAVIORTYPE_SCRIPT: pg::set_type(m, id_, pg::BehaviorType::Script); break;
    case CKBEHAVIORTYPE_BASE: pg::set_type(m, id_, pg::BehaviorType::Base); break;
    case CKBEHAVIORTYPE_BEHAVIOR: pg::set_type(m, id_, pg::BehaviorType::Behavior); break;
    }
}

CK_BEHAVIOR_FLAGS CKBehavior::GetFlags() {
    return static_cast<CK_BEHAVIOR_FLAGS>(Access::flags(*this));
}

void CKBehavior::SetFlags(CK_BEHAVIOR_FLAGS flags) {
    Access::set_flags(*this, static_cast<CKDWORD>(flags));
}

CK_BEHAVIOR_FLAGS CKBehavior::ModifyFlags(CKDWORD Add, CKDWORD Remove) {
    Access::set_flags(*this, (Access::flags(*this) | Add) & ~Remove);
    return GetFlags();
}

CKBOOL CKBehavior::IsUsingFunction() {
    return (node_->flags & bf::UseFunction) != 0;
}

CKBOOL CKBehavior::IsTargetable() {
    return (node_->flags & bf::Targetable) != 0;
}

CK_CLASSID CKBehavior::GetCompatibleClassID() {
    return static_cast<CK_CLASSID>(node_->compatible_class);
}

int CKBehavior::GetPriority() {
    return node_->priority;
}

// ---- owner, parent and target

CKBeObject* CKBehavior::GetOwner() {
    return static_cast<CKBeObject*>(m_Context->GetObject(node_->owner_object));
}

CKBehavior* CKBehavior::GetParent() {
    return object<CKBehavior>(*engine_, node_->parent);
}

CKBehavior* CKBehavior::GetOwnerScript() {
    CKBehavior* top = this;
    while (CKBehavior* const parent = top->GetParent())
        top = parent;
    return top->node_->flags & bf::Script ? top : nullptr;
}

CKBOOL CKBehavior::IsUsingTarget() {
    return static_cast<bool>(node_->target);
}

CKParameterIn* CKBehavior::GetTargetParameter() {
    return object<CKParameterIn>(*engine_, node_->target);
}

namespace {

// `CK_ID id = 0; p->GetValue(&id);`, of a value of any size its first bytes.
CK_ID id_in(CKParameter* p) {
    CK_ID id = 0;
    if (const void* const data = p ? Access::read(*p, true) : nullptr) {
        const auto size = static_cast<std::size_t>(p->GetDataSize());
        if (size >= sizeof id)
            std::memcpy(&id, data, sizeof id);  // almost always, and no call
        else
            std::memcpy(&id, data, size);
    }
    return id;
}

// The other way: a wider value is zero after the id.
CKERROR put_id(CKParameter* p, CKObject* obj) {
    if (!p)
        return CKERR_INVALIDPARAMETER;
    const CK_ID id = obj ? obj->GetID() : 0;
    if (static_cast<std::size_t>(p->GetDataSize()) <= sizeof id) {
        p->SetValue(&id);
        return CK_OK;
    }
    std::vector<CKBYTE> bytes(static_cast<std::size_t>(p->GetDataSize()));
    std::memcpy(bytes.data(), &id, sizeof id);
    p->SetValue(bytes.data());
    return CK_OK;
}

}  // namespace

CKBeObject* CKBehavior::GetTarget() {
    if (link_ && link_->target.data && link_->target.size == sizeof(CK_ID)) {
        CK_ID id;
        std::memcpy(&id, link_->target.data, sizeof id);
        CKObject* const found = m_Context->GetObject(id);
        return CKIsChildClassOf(found, link_->target_class) ? static_cast<CKBeObject*>(found) : nullptr;
    }
    if (!node_->target)
        return GetOwner();
    CKParameterIn* const target = GetTargetParameter();
    if (!target)
        return nullptr;
    CKObject* const found = m_Context->GetObject(id_in(target->GetRealSource()));
    const CK_CLASSID wanted = m_Context->GetParameterManager()->TypeToClassID(target->GetType());
    return CKIsChildClassOf(found, wanted) ? static_cast<CKBeObject*>(found) : nullptr;
}

CKBOOL CKBehavior::IsParentScriptActiveInScene(CKScene* scn) {
    CKBeObject* const owner = GetOwner();
    if (!owner)
        return FALSE;
    if (owner->GetClassID() == CKCID_LEVEL)
        return TRUE;
    if (!owner->IsInScene(scn))
        return FALSE;
    CKBehavior* top = this;
    while (CKBehavior* const parent = top->GetParent())
        top = parent;
    return (scn->GetObjectFlags(top) & CK_SCENEOBJECT_ACTIVE) != 0;
}

// ---- function, callback and prototype

CKBEHAVIORFCT CKBehavior::GetFunction() {
    return function_;
}

int CKBehavior::CallCallbackFunction(CKDWORD Message) {
    static constexpr CKDWORD MaskOf[] = {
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
    if (Message >= std::size(MaskOf) || !callback_ || !(MaskOf[Message] & callback_mask_))
        return CK_OK;
    CKBehaviorContext& context = m_Context->m_BehaviorContext;
    context.CallbackArg = callback_arg_;
    context.CallbackMessage = Message;
    context.Behavior = this;
    return callback_(context);
}

int CKBehavior::CallSubBehaviorsCallbackFunction(CKDWORD Message, CKGUID* behguid) {
    if (node_->kind == pg::BehaviorKind::Function)
        return !behguid || GetPrototypeGuid() == *behguid ? CallCallbackFunction(Message) : -1;
    int result = -1;
    for (int i = 0; i < GetSubBehaviorCount(); ++i)
        if (CKBehavior* const child = GetSubBehavior(i))
            if (const int r = child->CallSubBehaviorsCallbackFunction(Message, behguid); r >= 0)
                result = r;
    return result;
}

void CKBehavior::NotifyEdition() {
    CallCallbackFunction(CKM_BEHAVIOREDITED);
}

void CKBehavior::NotifySettingsEdition() {
    CallCallbackFunction(CKM_BEHAVIORSETTINGSEDITED);
}

CKGUID CKBehavior::GetPrototypeGuid() {
    const pg::Prototype* const p = engine_->scripts.module.prototype(node_->prototype);
    return p ? guid(p->guid) : CKGUID();
}

CKDWORD CKBehavior::GetVersion() {
    const pg::Prototype* const p = engine_->scripts.module.prototype(node_->prototype);
    return p ? p->version : 0;
}

CKBehaviorPrototype* CKBehavior::GetPrototype() {
    return CKGetPrototypeFromGuid(GetPrototypeGuid());
}

CKSTRING CKBehavior::GetPrototypeName() {
    CKBehaviorPrototype* const proto = GetPrototype();
    return proto ? proto->GetName() : nullptr;
}

// ---- the lists

CKBehaviorIO* CKBehavior::GetInput(int pos) { return object<CKBehaviorIO>(*engine_, at(node_->inputs, pos)); }
CKBehaviorIO* CKBehavior::GetOutput(int pos) { return object<CKBehaviorIO>(*engine_, at(node_->outputs, pos)); }
CKParameterIn* CKBehavior::GetInputParameter(int pos) {
    if (link_)
        return static_cast<CKParameterIn*>(link_->input_object(pos));
    return listed<CKParameterIn>(*engine_, node_->input_params, pos);
}
CKParameterOut* CKBehavior::GetOutputParameter(int pos) {
    if (link_)
        return static_cast<CKParameterOut*>(link_->output_object(pos));
    return listed<CKParameterOut>(*engine_, node_->output_params, pos);
}
CKParameterLocal* CKBehavior::GetLocalParameter(int pos) {
    if (link_)
        return static_cast<CKParameterLocal*>(link_->local_object(pos));
    return listed<CKParameterLocal>(*engine_, node_->local_params, pos);
}
CKBehavior* CKBehavior::GetSubBehavior(int pos) { return object<CKBehavior>(*engine_, at(node_->children, pos)); }
CKBehaviorLink* CKBehavior::GetSubBehaviorLink(int pos) {
    return object<CKBehaviorLink>(*engine_, at(node_->links, pos));
}
CKParameterOperation* CKBehavior::GetParameterOperation(int pos) {
    return object<CKParameterOperation>(*engine_, at(node_->operations, pos));
}

int CKBehavior::GetInputPosition(CKBehaviorIO* io) { return position(node_->inputs, Access::id(io)); }
int CKBehavior::GetOutputPosition(CKBehaviorIO* io) { return position(node_->outputs, Access::id(io)); }
int CKBehavior::GetInputParameterPosition(CKParameterIn* in) { return position(node_->input_params, Access::id(in)); }
int CKBehavior::GetOutputParameterPosition(CKParameterOut* p) { return position(node_->output_params, Access::id(p)); }
int CKBehavior::GetLocalParameterPosition(CKParameterLocal* p) { return position(node_->local_params, Access::id(p)); }

int CKBehavior::GetInputParameterCount() { return static_cast<int>(node_->input_params.size()); }
int CKBehavior::GetOutputParameterCount() { return static_cast<int>(node_->output_params.size()); }
int CKBehavior::GetLocalParameterCount() { return static_cast<int>(node_->local_params.size()); }
int CKBehavior::GetSubBehaviorCount() { return static_cast<int>(node_->children.size()); }
int CKBehavior::GetSubBehaviorLinkCount() { return static_cast<int>(node_->links.size()); }
int CKBehavior::GetParameterOperationCount() { return static_cast<int>(node_->operations.size()); }

// ---- the values of the parameters
//
// A block that runs on compiled code has a table of where they are (own/block_link.hpp), which is asked first. What it
// leaves out goes by the program, as everything of a behavior without one does.

namespace {

using Operand = CKBlockLink::Operand;

// CKParameter::GetValue and SetValue on a value that keeps its size.
bool read(const Operand* o, void* buf) {
    if (!o || !buf)
        return false;
    CKBlockLink::copy(buf, o->data, o->size);
    return true;
}
bool write(const Operand* o, const void* buf, int size) {
    if (!o || !buf || (size > 0 && static_cast<std::uint32_t>(size) != o->size))
        return false;
    o->write(buf);
    return true;
}
bool read_id(const Operand* o, CK_ID& id) {
    return o && o->size == sizeof id && read(o, &id);
}

}  // namespace

CKERROR CKBehavior::GetInputParameterValue(int pos, void* buf) {
    if (read(link_ ? link_->input_at(pos) : nullptr, buf))
        return CK_OK;
    CKParameterIn* const in = listed<CKParameterIn>(*engine_, node_->input_params, pos);
    return in ? in->GetValue(buf) : CKERR_INVALIDPARAMETER;
}

void* CKBehavior::GetInputParameterReadDataPtr(int pos) {
    if (const Operand* const o = link_ ? link_->input_at(pos) : nullptr)
        return o->lend();
    CKParameterIn* const in = listed<CKParameterIn>(*engine_, node_->input_params, pos);
    return in ? in->GetReadDataPtr() : nullptr;
}

void* CKBehavior::LendInput(CKLoan how, int pos) {
    if (const Operand* const o = link_ ? link_->input_at(pos) : nullptr)
        return o->lend(how);
    CKParameterIn* const in = listed<CKParameterIn>(*engine_, node_->input_params, pos);
    return in ? CKLend::Parameter(in, how) : nullptr;
}

CKObject* CKBehavior::GetInputParameterObject(int pos) {
    if (CK_ID id; read_id(link_ ? link_->input_at(pos) : nullptr, id))
        return m_Context->GetObject(id);
    CKParameterIn* const in = listed<CKParameterIn>(*engine_, node_->input_params, pos);
    return in ? m_Context->GetObject(id_in(in->GetRealSource())) : nullptr;
}

CKBOOL CKBehavior::IsInputParameterEnabled(int pos) {
    CKParameterIn* const in = listed<CKParameterIn>(*engine_, node_->input_params, pos);
    return in ? in->IsEnabled() : FALSE;
}

void CKBehavior::EnableInputParameter(int pos, CKBOOL enable) {
    if (CKParameterIn* const in = GetInputParameter(pos))
        in->Enable(enable);
}

CKERROR CKBehavior::GetOutputParameterValue(int pos, void* buf) {
    if (read(link_ ? link_->output_at(pos) : nullptr, buf))
        return CK_OK;
    CKParameterOut* const p = listed<CKParameterOut>(*engine_, node_->output_params, pos);
    return p ? p->GetValue(buf) : CKERR_INVALIDPARAMETER;
}

CKERROR CKBehavior::SetOutputParameterValue(int pos, const void* buf, int size) {
    if (const Operand* const o = link_ ? link_->output_at(pos) : nullptr; write(o, buf, size)) {
        link_->send(*o);
        return CK_OK;
    }
    CKParameterOut* const p = listed<CKParameterOut>(*engine_, node_->output_params, pos);
    return p ? p->SetValue(buf, size) : CKERR_INVALIDPARAMETER;
}

void* CKBehavior::GetOutputParameterWriteDataPtr(int pos) {
    if (const Operand* const o = link_ ? link_->output_at(pos) : nullptr)
        return o->lend();
    CKParameterOut* const p = listed<CKParameterOut>(*engine_, node_->output_params, pos);
    return p ? p->GetWriteDataPtr() : nullptr;
}

void* CKBehavior::LendOutput(CKLoan how, int pos) {
    if (const Operand* const o = link_ ? link_->output_at(pos) : nullptr)
        return o->lend(how);
    CKParameterOut* const p = listed<CKParameterOut>(*engine_, node_->output_params, pos);
    return p ? CKLend::Parameter(p, how) : nullptr;
}

CKERROR CKBehavior::SetOutputParameterObject(int pos, CKObject* obj) {
    return put_id(GetOutputParameter(pos), obj);
}

CKObject* CKBehavior::GetOutputParameterObject(int pos) {
    CKParameterOut* const p = listed<CKParameterOut>(*engine_, node_->output_params, pos);
    return p ? m_Context->GetObject(id_in(p)) : nullptr;
}

CKBOOL CKBehavior::IsOutputParameterEnabled(int pos) {
    CKParameterOut* const p = listed<CKParameterOut>(*engine_, node_->output_params, pos);
    return p ? p->IsEnabled() : FALSE;
}

void CKBehavior::EnableOutputParameter(int pos, CKBOOL enable) {
    if (CKParameterOut* const p = GetOutputParameter(pos))
        p->Enable(enable);
}

CKERROR CKBehavior::GetLocalParameterValue(int pos, void* buf) {
    if (read(link_ ? link_->local_at(pos) : nullptr, buf))
        return CK_OK;
    CKParameterLocal* const p = listed<CKParameterLocal>(*engine_, node_->local_params, pos);
    return p ? p->GetValue(buf) : CKERR_INVALIDPARAMETER;
}

CKERROR CKBehavior::SetLocalParameterValue(int pos, const void* buf, int size) {
    if (write(link_ ? link_->local_at(pos) : nullptr, buf, size))
        return CK_OK;
    CKParameterLocal* const p = listed<CKParameterLocal>(*engine_, node_->local_params, pos);
    return p ? p->SetValue(buf, size) : CKERR_INVALIDPARAMETER;
}

void* CKBehavior::GetLocalParameterWriteDataPtr(int pos) {
    if (const Operand* const o = link_ ? link_->local_at(pos) : nullptr)
        return o->lend();
    CKParameterLocal* const p = listed<CKParameterLocal>(*engine_, node_->local_params, pos);
    return p ? p->GetWriteDataPtr() : nullptr;
}

void* CKBehavior::GetLocalParameterReadDataPtr(int pos) {
    if (const Operand* const o = link_ ? link_->local_at(pos) : nullptr)
        return o->lend();
    CKParameterLocal* const p = listed<CKParameterLocal>(*engine_, node_->local_params, pos);
    return p ? p->GetReadDataPtr() : nullptr;
}

void* CKBehavior::LendLocal(CKLoan how, int pos) {
    if (const Operand* const o = link_ ? link_->local_at(pos) : nullptr)
        return o->lend(how);
    CKParameterLocal* const p = listed<CKParameterLocal>(*engine_, node_->local_params, pos);
    return p ? CKLend::Parameter(p, how) : nullptr;
}

CKObject* CKBehavior::GetLocalParameterObject(int pos) {
    if (CK_ID id; read_id(link_ ? link_->local_at(pos) : nullptr, id))
        return m_Context->GetObject(id);
    CKParameterLocal* const p = listed<CKParameterLocal>(*engine_, node_->local_params, pos);
    return p ? m_Context->GetObject(id_in(p)) : nullptr;
}

CKERROR CKBehavior::SetLocalParameterObject(int pos, CKObject* obj) {
    return put_id(GetLocalParameter(pos), obj);
}

CKBOOL CKBehavior::IsLocalParameterSetting(int pos) {
    CKBehaviorPrototype* const proto = GetPrototype();
    if (!proto || pos < 0)
        return FALSE;
    if (pos < proto->GetLocalParameterCount())
        return proto->GetLocalParameterList()[pos]->Type == 3;
    CKParameterLocal* const p = listed<CKParameterLocal>(*engine_, node_->local_params, pos);
    return p && (p->GetObjectFlags() & CK_PARAMETEROUT_SETTINGS);
}

void CKBehavior::SetInputParameterDefaultValue(CKParameterIn* pin, CKParameter* plink) {
    CKObject* const owner = pin->GetOwner();
    if (!owner || owner->GetClassID() != CKCID_BEHAVIOR)
        return;
    CKBehavior& behavior = static_cast<CKBehavior&>(*owner);
    CKBehaviorPrototype* const proto = behavior.GetPrototype();
    const int pos = behavior.GetInputParameterPosition(pin);
    if (!proto || pos < 0 || pos >= proto->GetInParameterCount())
        return;
    const CKPARAMETER_DESC& d = *proto->GetInParameterList()[pos];
    if (d.DefaultValueString)
        plink->SetStringValue(d.DefaultValueString);
    else if (d.DefaultValue && d.DefaultValueSize)
        plink->SetValue(d.DefaultValue, d.DefaultValueSize);
}

// ---- running

// Before the first frame: no port active, no link waiting, every countdown full. Which behaviors are active below stays
// to be asked for again.
void CKBehavior::Reset() {
    engine_->touched(id_);
    for (int i = 0; i < GetSubBehaviorLinkCount(); ++i)
        if (CKBehaviorLink* const link = GetSubBehaviorLink(i)) {
            link->ResetActivationDelay();
            reck2::state::write(&Access::countdown(*link), {Access::countdown(*link).left, 0});
        }
    for (int i = 0; i < GetSubBehaviorCount(); ++i)
        if (CKBehavior* const child = GetSubBehavior(i)) {
            child->Reset();
            child->bits_->set_active(false);
        }
    for (std::size_t i = 0; i < std::size_t{state_->shape.inputs} + state_->shape.outputs; ++i)
        reck2::state::write(state_->inputs() + i, 0);
    if (state_->shape.masks > 1 || state_->shape.links > reck2::own::SparseSet::Width ||
        state_->shape.inputs > reck2::own::SparseSet::Width || state_->shape.outputs > reck2::own::SparseSet::Width)
        engine_->scripts.nodes.kept(id_)->rebuild_index();
    bits_->set_waiting(false);
    constexpr std::uint64_t Asked = bf::ResetNextFrame | bf::DeactivateNextFrame | bf::ActivateNextFrame;
    reck2::state::write(&state_->flags, (state_->flags & ~Asked) | bf::LaunchedOnce);
    if (node_->flags & bf::Script)
        ActivateInput(0, TRUE);
}

void CKBehavior::ActivateWide(int pos, CKBOOL active, bool input) {
    const std::uint32_t* const port = input ? Input(pos) : Output(pos);
    if (!port)
        return;
    if (!input)
        BeforeOutput();
    else if (m_Context->m_BehaviorManager->m_CurrentBehavior != this)
        WakeScript();
    reck2::state::write(port, active ? reck2::own::PortActive : 0);
    const auto place = static_cast<std::uint32_t>(pos) + (input ? 0 : state_->shape.inputs);
    engine_->scripts.nodes.find(id_)->port_changed(place, active != FALSE);
}

void CKBehavior::TellRunner() {
    engine_->touched(id_);
}

void CKBehavior::WakeScript() {
    engine_->sleepers.wake(id_);
}

// A flag word of 0 says that nothing has reset the behavior yet: Reset leaves LAUNCHEDONCE in it.
void CKBehavior::Activate(CKBOOL Active, CKBOOL breset) {
    if (breset || Access::flags(*this) == 0)
        Reset();
    else
        engine_->touched(id_);
    bits_->set_active(Active != FALSE);
}

namespace {

// Longer than any way a program is read for.
constexpr int NoWay = 1000;

int shortest_delay(CKBehavior* from, CKBehavior* to, std::vector<CKBehavior*>& seen) {
    if (from == to)
        return 0;
    if (std::find(seen.begin(), seen.end(), from) != seen.end())
        return NoWay;
    seen.push_back(from);
    int shortest = NoWay;
    const reck2::own::Engine& e = Access::engine(from->GetCKContext());
    const pg::Module& m = e.scripts.module;
    for (const pg::IoId output : m.behavior(Access::id(from))->outputs) {
        const pg::Io* const io = m.io(output);
        if (!io)
            continue;
        for (const pg::LinkId id : io->links) {
            const pg::Link* const link = m.link(id);
            const pg::Io* const end = link ? m.io(link->end) : nullptr;
            if (!end || (end->object_flags & pg::object_flags::IoOut))
                continue;
            if (CKBehavior* const next = object<CKBehavior>(e, end->owner))
                shortest = std::min(shortest, link->initial_delay + shortest_delay(next, to, seen));
        }
    }
    return shortest;
}

}  // namespace

int CKBehavior::GetShortestDelay(CKBehavior* beh) {
    std::vector<CKBehavior*> seen;
    return shortest_delay(this, beh, seen);
}

float CKBehavior::GetLastExecutionTime() {
    return execution_time_;
}

void CKBehavior::ResetExecutionTime() {
    execution_time_ = 0.0f;
    for (int i = 0; i < GetSubBehaviorCount(); ++i)
        if (CKBehavior* const child = GetSubBehavior(i))
            child->ResetExecutionTime();
}

// ---- for the editor

CKStateChunk* CKBehavior::GetInterfaceChunk() {
    return interface_chunk_;
}

void CKBehavior::SetInterfaceChunk(CKStateChunk* state) {
    delete interface_chunk_;
    interface_chunk_ = state;
}

void CKBehavior::ErrorMessage(CKSTRING Error, CKSTRING Context, CKBOOL ShowOwner, CKBOOL ShowScript) {
    std::string text = std::string(m_Name ? m_Name : "Unnamed Behavior") + "=>" + (Error ? Error : "Error");
    if (Context)
        text += std::string("(") + Context + ")";
    CKBehavior* top = this;
    if (ShowScript) {
        while (CKBehavior* const parent = top->GetParent())
            top = parent;
        text += top->m_Name ? std::string("\nScript:") + top->m_Name : "\nUnnamed Script";
    }
    if (ShowOwner) {
        CKBeObject* const owner = top->GetOwner();
        if (owner)
            text += owner->GetName() ? std::string("\nOwner:") + owner->GetName() : "\nUnnamed Owner";
        else
            text += "\nNot applied to any object";
    }
    m_Context->OutputToConsole(text.data(), TRUE);
}

void CKBehavior::ErrorMessage(CKSTRING Error, CKDWORD Context, CKBOOL ShowOwner, CKBOOL ShowScript) {
    const char* what = "Execution";
    switch (Context) {
    case CKM_BEHAVIORPRESAVE: what = "Pre Save"; break;
    case CKM_BEHAVIORATTACH: what = "Attach"; break;
    case CKM_BEHAVIORDETACH: what = "Detach"; break;
    case CKM_BEHAVIORPAUSE: what = "Pause"; break;
    case CKM_BEHAVIORRESUME: what = "Resume"; break;
    case CKM_BEHAVIORRESET: what = "Reset"; break;
    case CKM_BEHAVIORPOSTSAVE: what = "Post Save"; break;
    case CKM_BEHAVIORLOAD: what = "Load"; break;
    case CKM_BEHAVIOREDITED: what = "Parameters Edition"; break;
    case CKM_BEHAVIORSETTINGSEDITED: what = "Settings Edition"; break;
    case CKM_BEHAVIORREADSTATE: what = "Read State"; break;
    case CKM_BEHAVIORNEWSCENE: what = "New Scene"; break;
    case CKM_BEHAVIORACTIVATESCRIPT: what = "Activate Script"; break;
    case CKM_BEHAVIORDEACTIVATESCRIPT: what = "Deactivate Script"; break;
    default: break;
    }
    ErrorMessage(Error, const_cast<CKSTRING>(what), ShowOwner, ShowScript);
}
