#include "reck2/own/engine.hpp"

#include <algorithm>
#include <utility>

#include "access.hpp"

namespace reck2::own {

using program::Kind;
using program::Ref;

Ref Engine::take(Kind kind) {
    return scripts.module.kind(waiting_) == kind ? std::exchange(waiting_, {}) : Ref{};
}

bool Engine::hold(Ref entry, CKObject& object) {
    if (entry.index >= objects_.size())
        objects_.resize(std::max<std::size_t>(entry.index + 1, objects_.size() * 2));
    objects_[entry.index] = {entry.generation, &object};
    const bool fresh = !scripts.nodes.has(entry);
    if (fresh)
        scripts.nodes.add(scripts.module, entry);
    Access::place(scripts.nodes, entry, *scripts.module.kind(entry), object);
    program::set_object_id(scripts.module, entry, object.m_ID);
    return fresh;
}

void Engine::release(Ref entry, const CKObject& object) {
    if (this->object(entry) != &object)
        return;
    objects_[entry.index] = {};
    const auto* const value = scripts.module.param(scripts.module.as_param(entry));
    const bool loose = value && !value->owner;
    scripts.module.free_entry(entry);
    scripts.nodes.remove(entry, loose);
}

void Engine::moved(std::span<const Ref> entries) {
    for (const Ref entry : entries)
        if (CKObject* o = object(entry))
            Access::place(scripts.nodes, entry, *scripts.module.kind(entry), *o);
}

void Engine::refresh() {
    for (std::uint32_t i = 0; i < objects_.size(); ++i) {
        const Ref entry = scripts.module.entry(i);
        CKObject* const o = object(entry);
        if (!o)
            continue;
        const Kind kind = *scripts.module.kind(entry);
        Access::place(scripts.nodes, entry, kind, *o);
        if (kind == Kind::Param)
            Access::retype(*static_cast<CKParameter*>(o));
        else if (kind == Kind::ParamIn)
            Access::retype(*static_cast<CKParameterIn*>(o));
    }
}

std::uint32_t Engine::number(Function function) {
    const auto it = std::find(functions_.begin(), functions_.end(), function);
    const auto i = static_cast<std::uint32_t>(it - functions_.begin());
    if (it == functions_.end())
        functions_.push_back(function);
    return FirstFunction + i;
}

Ref Access::entry(CKObject* o) {
    if (!o)
        return {};
    switch (o->GetClassID()) {
    case CKCID_BEHAVIOR: return id(static_cast<CKBehavior*>(o));
    case CKCID_BEHAVIORIO: return id(static_cast<CKBehaviorIO*>(o));
    case CKCID_BEHAVIORLINK: return id(static_cast<CKBehaviorLink*>(o));
    case CKCID_PARAMETERIN: return id(static_cast<CKParameterIn*>(o));
    case CKCID_PARAMETER:
    case CKCID_PARAMETEROUT:
    case CKCID_PARAMETERLOCAL: return id(static_cast<CKParameter*>(o));
    case CKCID_PARAMETEROPERATION: return id(static_cast<CKParameterOperation*>(o));
    default: return {};
    }
}

static std::uint16_t direct_ports(std::uint32_t count) {
    return count <= SparseSet::Width ? static_cast<std::uint16_t>(count) : 0;
}

void Access::place(const Nodes& nodes, Ref entry, Kind kind, CKObject& o) {
    switch (kind) {
    case Kind::Behavior: {
        Node* const node = nodes.kept(program::BehaviorId{entry.index, entry.generation});
        auto& b = static_cast<CKBehavior&>(o);
        b.state_ = node ? static_cast<NodeRecord*>(node->record) : nullptr;
        b.bits_ = node ? node->bits.address() : nullptr;
        b.direct_inputs_ = node ? direct_ports(node->record->shape.inputs) : 0;
        b.direct_outputs_ = node ? direct_ports(node->record->shape.outputs) : 0;
        break;
    }
    case Kind::Io: {
        Port* const port = nodes.kept(program::IoId{entry.index, entry.generation});
        static_cast<CKBehaviorIO&>(o).state_ = port ? static_cast<std::uint32_t*>(port->word) : nullptr;
        break;
    }
    case Kind::Link: {
        Arc* const arc = nodes.kept(program::LinkId{entry.index, entry.generation});
        static_cast<CKBehaviorLink&>(o).state_ = arc ? static_cast<Countdown*>(arc->down) : nullptr;
        break;
    }
    case Kind::Param: static_cast<CKParameter&>(o).value_ = nodes.value({entry.index, entry.generation}); break;
    case Kind::ParamIn: static_cast<CKParameterIn&>(o).bits_ = nodes.bits({entry.index, entry.generation}); break;
    case Kind::Operation:
    case Kind::Prototype: break;
    }
}

bool Access::placed(const Nodes& nodes, Ref entry, CKObject& o) {
    switch (o.GetClassID()) {
    case CKCID_BEHAVIOR: {
        const Node* const node = nodes.find(program::BehaviorId{entry.index, entry.generation});
        const auto& b = static_cast<CKBehavior&>(o);
        return b.state_ == nodes.node({entry.index, entry.generation}) && b.bits_ == (node ? node->bits.address() : nullptr) &&
               b.direct_inputs_ == (node ? direct_ports(node->record->shape.inputs) : 0) &&
               b.direct_outputs_ == (node ? direct_ports(node->record->shape.outputs) : 0);
    }
    case CKCID_BEHAVIORIO: return static_cast<CKBehaviorIO&>(o).state_ == nodes.port({entry.index, entry.generation});
    case CKCID_BEHAVIORLINK:
        return static_cast<CKBehaviorLink&>(o).state_ == nodes.countdown({entry.index, entry.generation});
    case CKCID_PARAMETEROUT:
    case CKCID_PARAMETERLOCAL:
        return static_cast<CKParameter&>(o).value_ == nodes.value({entry.index, entry.generation});
    case CKCID_PARAMETERIN: return static_cast<CKParameterIn&>(o).bits_ == nodes.bits({entry.index, entry.generation});
    default: return true;
    }
}

void Access::retype(CKParameter& p) {
    p.type_ = p.m_Context->GetParameterManager()->GetParameterTypeDescription(guid(p.node_->type));
}

void Access::retype(CKParameterIn& p) {
    p.type_ = p.m_Context->GetParameterManager()->GetParameterTypeDescription(guid(p.node_->type));
}

}  // namespace reck2::own
