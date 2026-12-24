// The object services of CKBehavior. They follow src/CKBehavior.cpp of doyaGu's CK2 (https://github.com/doyaGu/CK2,
// Apache License 2.0), at Swung0x48/CK2 18ad761; this file stays under that licence. Changed by reCK2: what they read and
// write is the program module and the records of the scripts' state.

#include <cstring>
#include <utility>

#include "services.hpp"

namespace pg = reck2::program;
namespace bf = reck2::program::behavior_flags;
using reck2::own::Access;
using reck2::own::Engine;
using reck2::own::object;

namespace {

// ---- saving and loading

// The lists of a behavior, each with its bit in a saved behavior's word of lists, in the order they are saved in from
// data version 5 on.
template <typename Behavior, typename Visit>
void each_list(Behavior& b, Visit visit) {
    visit(CK_STATESAVE_BEHAVIORSUBBEHAV, b.children);
    visit(CK_STATESAVE_BEHAVIORSUBLINKS, b.links);
    visit(CK_STATESAVE_BEHAVIOROPERATIONS, b.operations);
    visit(CK_STATESAVE_BEHAVIORINPARAMS, b.input_params);
    visit(CK_STATESAVE_BEHAVIOROUTPARAMS, b.output_params);
    visit(CK_STATESAVE_BEHAVIORLOCALPARAMS, b.local_params);
    visit(CK_STATESAVE_BEHAVIORINPUTS, b.inputs);
    visit(CK_STATESAVE_BEHAVIOROUTPUTS, b.outputs);
}

constexpr CKDWORD GraphLists =
    CK_STATESAVE_BEHAVIORSUBBEHAV | CK_STATESAVE_BEHAVIORSUBLINKS | CK_STATESAVE_BEHAVIOROPERATIONS;

// What a chunk made without a file holds: objects that have their state in it.
void save_states(CKStateChunk& chunk, CKDWORD identifier, const std::vector<CKObject*>& objects, CKDWORD flags) {
    chunk.WriteIdentifier(identifier);
    chunk.WriteInt(static_cast<int>(objects.size()));
    for (CKObject* const o : objects) {
        CKStateChunk* const state = o ? o->Save(nullptr, flags) : nullptr;
        chunk.WriteObject(o);
        chunk.WriteSubChunk(state);
        delete state;
    }
}

void load_states(CKContext* context, CKStateChunk& chunk, CKDWORD identifier) {
    if (!chunk.SeekIdentifier(identifier))
        return;
    for (int left = chunk.ReadInt(); left > 0; --left) {
        CKObject* const o = context->GetObject(chunk.ReadObjectID());
        CKStateChunk* const state = chunk.ReadSubChunk();
        if (o && state)
            o->Load(state, nullptr);
        delete state;
    }
}

// The behavior's owner in the module, which has to know the object's class.
void set_owner_object(Engine& engine, pg::BehaviorId b, CKObject* owner) {
    pg::Module& m = engine.scripts.module;
    if (owner) {
        CKParameterManager* const types = owner->GetCKContext()->GetParameterManager();
        const CK_CLASSID cid = owner->GetClassID();
        m.declare_object(owner->GetID(), {static_cast<std::uint32_t>(cid),
                                          reck2::own::guid(types->ParameterTypeToGuid(types->ClassIDToType(cid)))});
    }
    m.behavior_mut(b)->owner_object = owner ? owner->GetID() : 0;
}

// The files of data version 5 and later keep a behavior in one piece.
void load_program(CKBehavior& b, Engine& engine, CKStateChunk& chunk) {
    const CKDWORD flags = chunk.ReadDword();
    Access::set_flags(b, flags & ~(bf::Active | bf::Priority | bf::CompatibleClassId | bf::ExecutedLastFrame |
                                   bf::DeactivateNextFrame | bf::ResetNextFrame | bf::ActivateNextFrame));
    if (flags & bf::BuildingBlock) {
        b.UseFunction();
        const CKGUID guid = chunk.ReadGuid();
        b.SetPrototypeGuid(guid);
        b.SetVersion(chunk.ReadDword());
        b.InitFctPtrFromGuid(guid);
    } else {
        b.UseGraph();
    }
    pg::Behavior& node = *engine.scripts.module.behavior_mut(Access::id(&b));
    if (flags & bf::Priority)
        node.priority = chunk.ReadInt();
    if (flags & bf::CompatibleClassId)
        node.compatible_class = chunk.ReadDword();
    if (flags & bf::Targetable)
        reck2::own::read(engine, b.GetCKContext(), chunk, node.target);
    const CKDWORD saved = chunk.ReadDword() & (flags & bf::BuildingBlock ? ~GraphLists : ~CKDWORD{0});
    each_list(node, [&](CKDWORD bit, auto& list) {
        if (saved & bit)
            reck2::own::read(engine, b.GetCKContext(), chunk, list);
    });
}

// Before it: the lists each under their own identifier, and up to version 1 everything else too.
void load_old_program(CKBehavior& b, Engine& engine, CKStateChunk& chunk) {
    CKContext* const context = b.GetCKContext();
    pg::Behavior& node = *engine.scripts.module.behavior_mut(Access::id(&b));
    const auto use = [&](bool function, CKGUID guid) {
        if (!function)
            return b.UseGraph();
        b.UseFunction();
        b.SetPrototypeGuid(guid);
        b.InitFctPtrFromGuid(guid);
    };
    if (chunk.SeekIdentifier(CK_STATESAVE_BEHAVIORNEWDATA)) {
        const CKGUID guid = chunk.ReadGuid();
        const CKDWORD flags = chunk.ReadDword();
        Access::set_flags(b, flags & ~(bf::ActivateNextFrame | bf::ResetNextFrame | bf::DeactivateNextFrame |
                                       bf::ExecutedLastFrame));
        use(flags & bf::BuildingBlock, guid);
        node.compatible_class = chunk.ReadDword();
        b.SetType(static_cast<CK_BEHAVIOR_TYPE>(chunk.ReadDword()));
        node.priority = chunk.ReadInt();
        set_owner_object(engine, Access::id(&b), chunk.ReadObject(context));
        const CKDWORD version = chunk.ReadDword();
        b.SetVersion(version ? version : 0x00010000);  // of a graph it is nothing
    } else {
        CKGUID guid;
        if (chunk.SeekIdentifier(CK_STATESAVE_BEHAVIORPROTOGUID))
            guid = chunk.ReadGuid();
        if (chunk.SeekIdentifier(CK_STATESAVE_BEHAVIORFLAGS)) {
            const CKDWORD flags = chunk.ReadDword();
            Access::set_flags(b, flags);
            use(flags & bf::UseFunction, guid);
        }
        if (chunk.SeekIdentifier(CK_STATESAVE_BEHAVIORCOMPATIBLECID))
            node.compatible_class = chunk.ReadDword();
        if (chunk.SeekIdentifier(CK_STATESAVE_BEHAVIORTYPE))
            b.SetType(static_cast<CK_BEHAVIOR_TYPE>(chunk.ReadDword()));
        if (chunk.SeekIdentifier(CK_STATESAVE_BEHAVIOROWNER))
            set_owner_object(engine, Access::id(&b), chunk.ReadObject(context));
        if (chunk.SeekIdentifier(CK_STATESAVE_BEHAVIORPRIORITY))
            node.priority = chunk.ReadInt();
        if (chunk.SeekIdentifier(CK_STATESAVE_BEHAVIORTARGET))
            reck2::own::read(engine, context, chunk, node.target);
    }
    if (chunk.GetDataVersion() >= 5)
        return;
    const bool graph = node.kind == pg::BehaviorKind::Graph;
    each_list(node, [&](CKDWORD identifier, auto& list) {
        if ((graph || !(identifier & GraphLists)) && chunk.SeekIdentifier(identifier))
            reck2::own::read(engine, context, chunk, list);
    });
}

// ---- what follows a load

// The name the prototype gives, shared with it.
void take_name(CKObject& o, const char* name) {
    if (name && (!o.GetName() || std::strcmp(o.GetName(), name) != 0))
        o.SetName(const_cast<CKSTRING>(name), TRUE);
}

// From a root down: what the objects of a behavior are named, whose they are, and the order of its children.
void settle(Engine& engine, CKBehavior& b) {
    pg::Module& m = engine.scripts.module;
    CKBehaviorPrototype* const proto = b.GetPrototype();
    if (proto) {
        const char* const name = proto->GetName() ? proto->GetName() : "";
        if (std::strcmp(name, "Particle Systems") != 0 && std::strcmp(name, "Eval") != 0)
            b.SetName(const_cast<CKSTRING>(name), TRUE);
    }
    const auto own = [&](auto* o, const char* name) {
        if (!o)
            return;
        o->SetOwner(&b);
        take_name(*o, name);
    };
    if (CKParameterIn* const target = b.GetTargetParameter())
        target->SetOwner(&b);
    for (int i = 0; i < b.GetInputParameterCount(); ++i)
        own(b.GetInputParameter(i), proto ? proto->GetInParamName(i) : nullptr);
    for (int i = 0; i < b.GetOutputParameterCount(); ++i)
        if (CKParameterOut* const p = b.GetOutputParameter(i); p && !(p->GetObjectFlags() & CK_PARAMETEROUT_PARAMOP))
            own(p, proto ? proto->GetOutParamName(i) : nullptr);
    for (int i = 0; i < b.GetLocalParameterCount(); ++i)
        own(b.GetLocalParameter(i), proto ? proto->GetLocalParamName(i) : nullptr);
    for (int i = 0; i < b.GetInputCount(); ++i)
        own(b.GetInput(i), proto ? proto->GetInIOName(i) : nullptr);
    for (int i = 0; i < b.GetOutputCount(); ++i)
        own(b.GetOutput(i), proto ? proto->GetOutIOName(i) : nullptr);

    CKBehavior* last = nullptr;
    for (int i = 0; i < b.GetSubBehaviorCount(); ++i)
        if (CKBehavior* const child = b.GetSubBehavior(i)) {
            pg::Behavior& node = *m.behavior_mut(Access::id(child));
            node.parent = Access::id(&b);
            node.flags &= ~bf::Topmost;
            settle(engine, *child);
            last = child;
        }
    if (last)
        pg::set_priority(m, Access::id(last), last->GetPriority());  // sorts the children
    for (int i = 0; i < b.GetParameterOperationCount(); ++i)
        if (CKParameterOperation* const operation = b.GetParameterOperation(i)) {
            operation->SetOwner(&b);
            operation->Update();
        }
}

}  // namespace

// ---- saving

void CKBehavior::PreSave(CKFile* file, CKDWORD flags) {
    CKObject::PreSave(file, flags);
    const auto save = [&](const auto& list) {
        for (const pg::Ref entry : list)
            file->SaveObject(engine_->object(entry));
    };
    save(node_->children);
    save(node_->links);
    save(node_->operations);
    save(node_->inputs);
    save(node_->outputs);
    save(node_->input_params);
    save(node_->output_params);
    save(node_->local_params);
    file->SaveObject(GetTargetParameter());
}

CKStateChunk* CKBehavior::Save(CKFile* file, CKDWORD flags) {
    CKStateChunk* const base = CKObject::Save(file, flags);
    if (!file && !(flags & CK_STATESAVE_BEHAVIORONLY))
        return base;
    CKStateChunk* const chunk = CreateCKStateChunk(CKCID_BEHAVIOR, file);
    chunk->StartWrite();
    chunk->AddChunkAndDelete(base);

    if (!file) {
        const bool block = (node_->flags & bf::BuildingBlock) != 0;
        if ((flags & CK_STATESAVE_BEHAVIORSUBBEHAV) && !node_->children.empty()) {
            std::vector<CKObject*> children;
            for (const pg::BehaviorId id : node_->children)
                children.push_back(engine_->object(id));
            save_states(*chunk, CK_STATESAVE_BEHAVIORSUBBEHAV, children, flags);
        }
        if ((flags & CK_STATESAVE_BEHAVIORLOCALPARAMS) && !block) {
            std::vector<CKObject*> locals;
            for (const pg::ParamId id : node_->local_params)
                locals.push_back(engine_->object(id));
            const bool only_these = flags == (CK_STATESAVE_BEHAVIORSUBBEHAV | CK_STATESAVE_BEHAVIORLOCALPARAMS);
            save_states(*chunk, CK_STATESAVE_BEHAVIORLOCALPARAMS, locals,
                        only_these ? CKDWORD{CK_STATESAVE_BEHAVIORFLAGS} : ~CKDWORD{0});
        }
        chunk->CloseChunk();
        return chunk;
    }

    if (m_Context->m_InterfaceMode && !(m_Context->GetFileWriteMode() & CKFILE_FORVIEWER)) {
        chunk->WriteIdentifier(CK_STATESAVE_BEHAVIORINTERFACE);
        chunk->WriteSubChunk(interface_chunk_);
    }
    CKDWORD word = Access::flags(*this) & ~bf::LaunchedOnce;  // what ran is not saved
    if (!(word & bf::BuildingBlock))
        word &= ~bf::Locked;
    if (node_->priority != 0)
        word |= bf::Priority;
    if (node_->compatible_class != CKCID_BEOBJECT)
        word |= bf::CompatibleClassId;
    chunk->WriteIdentifier(CK_STATESAVE_BEHAVIORNEWDATA);
    chunk->WriteDword(word);
    if (word & bf::BuildingBlock) {
        chunk->WriteGuid(GetPrototypeGuid());
        chunk->WriteDword(GetVersion());
    }
    if (word & bf::Priority)
        chunk->WriteInt(node_->priority);
    if (word & bf::CompatibleClassId)
        chunk->WriteDword(node_->compatible_class);
    if (word & bf::Targetable)
        chunk->WriteObject(GetTargetParameter());
    CKDWORD saved = 0;
    each_list(*node_, [&](CKDWORD bit, const auto& list) { saved |= list.empty() ? 0 : bit; });
    chunk->WriteDword(saved);
    each_list(*node_, [&](CKDWORD, const auto& list) {
        if (!list.empty())
            reck2::own::write(*engine_, *chunk, list);
    });

    CKScene* const scene = file->m_SceneSaved ? nullptr : m_Context->GetCurrentScene();
    if (const CKSceneObjectDesc* const desc = scene ? scene->GetSceneObjectDesc(this) : nullptr) {
        chunk->WriteIdentifier(CK_STATESAVE_BEHAVIORSINGLEACTIVITY);
        chunk->WriteDword(desc->m_Global | (desc->m_InitialValue ? CK_SCENEOBJECT_INTERNAL_IC : 0));
    }
    chunk->CloseChunk();
    return chunk;
}

// ---- loading

// Without a file only state comes back, that of the behaviors below and of the local parameters.
CKERROR CKBehavior::Load(CKStateChunk* chunk, CKFile* file) {
    if (!chunk)
        return CKERR_INVALIDPARAMETER;
    CKObject::Load(chunk, file);
    if (!file) {
        load_states(m_Context, *chunk, CK_STATESAVE_BEHAVIORSUBBEHAV);
        load_states(m_Context, *chunk, CK_STATESAVE_BEHAVIORLOCALPARAMS);
        CallCallbackFunction(CKM_BEHAVIORREADSTATE);
    } else {
        pg::Module& m = engine_->scripts.module;
        pg::Batch batch(m);
        pg::Behavior& node = *m.behavior_mut(id_);
        Access::set_flags(*this, 0);
        node.compatible_class = CKCID_BEOBJECT;
        node.priority = 0;
        node.target = {};
        if (chunk->GetDataVersion() >= 5 && chunk->SeekIdentifier(CK_STATESAVE_BEHAVIORNEWDATA))
            load_program(*this, *engine_, *chunk);
        else
            load_old_program(*this, *engine_, *chunk);
        if (chunk->SeekIdentifier(CK_STATESAVE_BEHAVIORINTERFACE) && m_Context->m_InterfaceMode)
            SetInterfaceChunk(chunk->ReadSubChunk());
        CKBehaviorPrototype* const proto = GetPrototype();
        if (proto && proto->IsRunTime())
            m_Context->m_RunTime = TRUE;
        state_->flags &= ~bf::LaunchedOnce;
        m.touch(id_);
        engine_->level(id_);
    }
    if (chunk->SeekIdentifier(CK_STATESAVE_BEHAVIORSINGLEACTIVITY))
        m_Context->m_ObjectManager->AddSingleObjectActivity(this, chunk->ReadDword());
    return CK_OK;
}

void CKBehavior::PostLoad() {
    if (node_->flags & (bf::Script | bf::Topmost)) {
        pg::Batch batch(engine_->scripts.module);
        settle(*engine_, *this);
    }
    CKObject::PostLoad();
}

// An operation that files list in several graphs belongs to the lowest of them.
void CKBehavior::ApplyPatchLoad() {
    pg::Batch batch(engine_->scripts.module);
    for (int i = 0; i < GetParameterOperationCount(); ++i) {
        CKParameterOperation* const operation = GetParameterOperation(i);
        if (!operation || operation->GetOwner() == this)
            continue;
        for (CKBehavior* above = GetParent(); above; above = above->GetParent())
            above->RemoveParameterOperation(operation);
        operation->SetOwner(this);
    }
}

// ---- deleting

// Out of the list of its object or of its graph.
void CKBehavior::PreDelete() {
    if (node_->flags & bf::Script) {
        CKBeObject* const owner = GetOwner();
        if (owner && !owner->IsToBeDeleted() && owner->m_ScriptArray)
            owner->m_ScriptArray->Remove(this);
    } else if (reck2::own::stays(*engine_, node_->parent)) {
        pg::Module& m = engine_->scripts.module;
        if (reck2::own::erase(m.behavior_mut(node_->parent)->children, id_))
            m.touch(node_->parent);
    }
}

int CKBehavior::GetMemoryOccupation() {
    std::size_t entries = 0;
    each_list(*node_, [&](CKDWORD, const auto& list) { entries += list.size(); });
    return CKSceneObject::GetMemoryOccupation() +
           static_cast<int>(sizeof(CKBehavior) - sizeof(CKSceneObject) +
                            reck2::own::NodeRecord::bytes(state_->shape) + sizeof(pg::Behavior) +
                            entries * sizeof(pg::Ref));
}

CKBOOL CKBehavior::IsObjectUsed(CKObject* obj, CK_CLASSID cid) {
    const pg::Ref entry = Access::entry(obj);
    bool used = entry && entry == node_->target;
    each_list(*node_, [&](CKDWORD, const auto& list) { used = used || reck2::own::lists(list, entry); });
    return used ? TRUE : CKObject::IsObjectUsed(obj, cid);
}

// ---- copying, and what a deletion takes with it

CKERROR CKBehavior::PrepareDependencies(CKDependenciesContext& context) {
    if (const CKERROR err = CKObject::PrepareDependencies(context); err != CK_OK)
        return err;
    if (CKBeObject* const owner = GetOwner()) {
        if (context.IsInMode(CK_DEPENDENCIES_BUILD))
            owner->PrepareDependencies(context);
        if (context.IsInMode(CK_DEPENDENCIES_DELETE))
            CallCallbackFunction(CKM_BEHAVIORDETACH);
    }
    context.GetClassDependencies(m_ClassID);
    if (CKParameterIn* const target = GetTargetParameter())
        target->PrepareDependencies(context);
    // The order gives the copies their numbers.
    const auto prepare = [&](const auto& list) {
        for (std::size_t i = 0; i < list.size(); ++i)
            if (CKObject* const o = engine_->object(list[i]))
                o->PrepareDependencies(context);
    };
    prepare(node_->inputs);
    prepare(node_->outputs);
    prepare(node_->links);
    prepare(node_->children);
    prepare(node_->operations);
    prepare(node_->input_params);
    prepare(node_->output_params);
    prepare(node_->local_params);
    return context.FinishPrepareDependencies(this, m_ClassID);
}

// Its lists name the objects of the original until RemapDependencies.
CKERROR CKBehavior::Copy(CKObject& o, CKDependenciesContext& context) {
    if (const CKERROR err = CKObject::Copy(o, context); err != CK_OK)
        return err;
    CKBehavior& from = static_cast<CKBehavior&>(o);
    pg::Behavior& node = *engine_->scripts.module.behavior_mut(id_);
    pg::Behavior copy = *from.node_;
    copy.name = node.name;
    copy.object_id = node.object_id;
    copy.object_flags = node.object_flags;
    copy.structure_version = node.structure_version;
    node = std::move(copy);
    state_->flags = from.state_->flags;
    Access::bind(*this, from.function_, from.callback_, from.callback_mask_, from.callback_arg_);
    SetInterfaceChunk(from.interface_chunk_ ? CreateCKStateChunk(from.interface_chunk_) : nullptr);
    return CK_OK;
}

CKERROR CKBehavior::RemapDependencies(CKDependenciesContext& context) {
    if (const CKERROR err = CKObject::RemapDependencies(context); err != CK_OK)
        return err;
    pg::Module& m = engine_->scripts.module;
    pg::Behavior& node = *m.behavior_mut(id_);
    CK_ID owner = node.owner_object;
    const bool copied = owner && context.IsDependenciesHere(owner);
    owner = context.RemapID(owner);
    set_owner_object(*engine_, id_, m_Context->GetObject(owner));
    if (copied && !owner)
        RemoveFromAllScenes();

    reck2::own::remap(*engine_, context, node.parent);
    reck2::own::remap(*engine_, context, node.target);
    each_list(node, [&](CKDWORD, auto& list) { reck2::own::remap(*engine_, context, list); });
    m.touch(id_);
    engine_->level(id_);
    for (int i = 0; i < GetLocalParameterCount(); ++i)
        if (CKParameterLocal* const local = GetLocalParameter(i))
            local->SetOwner(this);
    if (m_Context->m_InterfaceMode && interface_chunk_)
        interface_chunk_->RemapObjects(m_Context, &context);
    if ((node.flags & bf::BuildingBlock) && node.owner_object)
        CallCallbackFunction(CKM_BEHAVIORATTACH);
    return CK_OK;
}

// ---- the class

CKSTRING CKBehavior::GetClassName() {
    return const_cast<CKSTRING>("Behavior");
}

int CKBehavior::GetDependenciesCount(int mode) {
    return CKObject::GetDependenciesCount(mode);
}

CKSTRING CKBehavior::GetDependencies(int i, int mode) {
    return CKObject::GetDependencies(i, mode);
}

void CKBehavior::Register() {
    CKPARAMETERFROMCLASS(CKBehavior, CKPGUID_BEHAVIOR);
    CKCLASSDEFAULTOPTIONS(CKBehavior, CK_DEPENDENCIES_COPY);
}

CKBehavior* CKBehavior::CreateInstance(CKContext* Context) {
    return new CKBehavior(Context);
}
