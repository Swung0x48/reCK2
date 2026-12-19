#include "reck2/program/program.hpp"

#include <cstddef>
#include <utility>

#include "reck2/program/flags.hpp"

namespace reck2::program {

namespace {

// A new entry's generation. Starting at 1 keeps a handle with generation 0
// from ever naming a live entry.
constexpr std::uint32_t FirstGeneration = 1;

template <Kind K>
Id<K> typed(Ref ref) {
    return Id<K>{ref.index, ref.generation};
}

}  // namespace

bool Io::is_input() const {
    return (object_flags & object_flags::IoIn) != 0;
}

bool Io::is_output() const {
    return (object_flags & object_flags::IoOut) != 0;
}

bool ParamIn::is_shared() const {
    return (object_flags & object_flags::ParamInShared) != 0;
}

std::uint32_t Module::find(Ref ref, Kind kind) const {
    if (ref.index >= slots_.size())
        return NoIndex;
    const Slot& slot = slots_[ref.index];
    if (slot.kind != kind || slot.generation != ref.generation)
        return NoIndex;
    return slot.index;
}

Ref Module::new_slot(Kind kind, std::uint32_t index) {
    const auto number = static_cast<std::uint32_t>(slots_.size());
    slots_.push_back(Slot{kind, FirstGeneration, index});
    return Ref{number, FirstGeneration};
}

// Read and mutable access: one pair per kind.

const Behavior* Module::behavior(BehaviorId id) const {
    const std::uint32_t i = find(id, Kind::Behavior);
    return i == NoIndex ? nullptr : &behaviors_[i];
}

const Io* Module::io(IoId id) const {
    const std::uint32_t i = find(id, Kind::Io);
    return i == NoIndex ? nullptr : &ios_[i];
}

const Link* Module::link(LinkId id) const {
    const std::uint32_t i = find(id, Kind::Link);
    return i == NoIndex ? nullptr : &links_[i];
}

const ParamIn* Module::param_in(ParamInId id) const {
    const std::uint32_t i = find(id, Kind::ParamIn);
    return i == NoIndex ? nullptr : &param_ins_[i];
}

const Param* Module::param(ParamId id) const {
    const std::uint32_t i = find(id, Kind::Param);
    return i == NoIndex ? nullptr : &params_[i];
}

const Operation* Module::operation(OperationId id) const {
    const std::uint32_t i = find(id, Kind::Operation);
    return i == NoIndex ? nullptr : &operations_[i];
}

const Prototype* Module::prototype(PrototypeId id) const {
    const std::uint32_t i = find(id, Kind::Prototype);
    return i == NoIndex ? nullptr : &prototypes_[i];
}

Behavior* Module::behavior_mut(BehaviorId id) {
    return const_cast<Behavior*>(behavior(id));
}

Io* Module::io_mut(IoId id) {
    return const_cast<Io*>(io(id));
}

Link* Module::link_mut(LinkId id) {
    return const_cast<Link*>(link(id));
}

ParamIn* Module::param_in_mut(ParamInId id) {
    return const_cast<ParamIn*>(param_in(id));
}

Param* Module::param_mut(ParamId id) {
    return const_cast<Param*>(param(id));
}

Operation* Module::operation_mut(OperationId id) {
    return const_cast<Operation*>(operation(id));
}

std::optional<Kind> Module::kind(Ref ref) const {
    if (ref.index >= slots_.size() || slots_[ref.index].generation != ref.generation)
        return std::nullopt;
    return slots_[ref.index].kind;
}

BehaviorId Module::as_behavior(Ref ref) const {
    return kind(ref) == Kind::Behavior ? typed<Kind::Behavior>(ref) : BehaviorId{};
}

ParamInId Module::as_param_in(Ref ref) const {
    return kind(ref) == Kind::ParamIn ? typed<Kind::ParamIn>(ref) : ParamInId{};
}

ParamId Module::as_param(Ref ref) const {
    return kind(ref) == Kind::Param ? typed<Kind::Param>(ref) : ParamId{};
}

OperationId Module::as_operation(Ref ref) const {
    return kind(ref) == Kind::Operation ? typed<Kind::Operation>(ref) : OperationId{};
}

std::uint32_t Module::entry_count() const {
    return static_cast<std::uint32_t>(slots_.size());
}

Ref Module::entry(std::uint32_t index) const {
    if (index >= slots_.size())
        return {};
    return Ref{index, slots_[index].generation};
}

// Constructors.

PrototypeId Module::add_prototype(Guid guid, std::uint32_t version) {
    for (std::size_t i = 0; i < prototypes_.size(); ++i) {
        if (prototypes_[i].guid == guid && prototypes_[i].version == version)
            return prototype_ids_[i];
    }
    const auto index = static_cast<std::uint32_t>(prototypes_.size());
    prototypes_.push_back(Prototype{guid, version});
    const PrototypeId id = typed<Kind::Prototype>(new_slot(Kind::Prototype, index));
    prototype_ids_.push_back(id);
    return id;
}

BehaviorId Module::add_behavior(BehaviorId parent, BehaviorKind kind, std::string_view name) {
    if (parent) {
        // Only a graph has children (CKBehavior::AddSubBehavior: !m_GraphData).
        const Behavior* p = behavior(parent);
        if (p == nullptr || p->kind != BehaviorKind::Graph)
            return {};
    }
    Behavior b;
    b.name = name;
    b.kind = kind;
    b.parent = parent;
    const auto index = static_cast<std::uint32_t>(behaviors_.size());
    behaviors_.push_back(std::move(b));
    const BehaviorId id = typed<Kind::Behavior>(new_slot(Kind::Behavior, index));
    if (parent)
        behavior_mut(parent)->children.push_back(id);
    return id;
}

BehaviorId Module::add_graph(BehaviorId parent, std::string_view name) {
    return add_behavior(parent, BehaviorKind::Graph, name);
}

BehaviorId Module::add_block(BehaviorId parent, PrototypeId proto, std::string_view name) {
    if (prototype(proto) == nullptr)
        return {};
    const BehaviorId id = add_behavior(parent, BehaviorKind::Function, name);
    if (Behavior* b = behavior_mut(id)) {
        b->prototype = proto;
        b->flags = behavior_flags::BuildingBlock | behavior_flags::UseFunction;
    }
    return id;
}

IoId Module::add_io(BehaviorId owner, std::uint32_t direction, std::string_view name) {
    if (behavior(owner) == nullptr)
        return {};
    const auto index = static_cast<std::uint32_t>(ios_.size());
    ios_.push_back(Io{std::string(name), direction, owner, {}});
    const IoId id = typed<Kind::Io>(new_slot(Kind::Io, index));
    Behavior& b = *behavior_mut(owner);
    (direction == object_flags::IoIn ? b.inputs : b.outputs).push_back(id);
    return id;
}

IoId Module::add_input(BehaviorId owner, std::string_view name) {
    return add_io(owner, object_flags::IoIn, name);
}

IoId Module::add_output(BehaviorId owner, std::string_view name) {
    return add_io(owner, object_flags::IoOut, name);
}

ParamInId Module::new_param_in(Ref owner, Guid type, std::string_view name) {
    const auto index = static_cast<std::uint32_t>(param_ins_.size());
    param_ins_.push_back(ParamIn{std::string(name), 0, type, owner, {}});
    return typed<Kind::ParamIn>(new_slot(Kind::ParamIn, index));
}

ParamId Module::new_param(Ref owner, ParamClass cls, Guid type, std::string_view name) {
    const auto index = static_cast<std::uint32_t>(params_.size());
    params_.push_back(Param{std::string(name), 0, cls, type, owner, {}});
    return typed<Kind::Param>(new_slot(Kind::Param, index));
}

ParamInId Module::add_input_param(BehaviorId owner, Guid type, std::string_view name) {
    if (behavior(owner) == nullptr)
        return {};
    const ParamInId id = new_param_in(owner, type, name);
    behavior_mut(owner)->input_params.push_back(id);
    return id;
}

ParamId Module::add_output_param(BehaviorId owner, Guid type, std::string_view name) {
    if (behavior(owner) == nullptr)
        return {};
    const ParamId id = new_param(owner, ParamClass::Out, type, name);
    behavior_mut(owner)->output_params.push_back(id);
    return id;
}

ParamId Module::add_local_param(BehaviorId owner, Guid type, std::string_view name) {
    if (behavior(owner) == nullptr)
        return {};
    const ParamId id = new_param(owner, ParamClass::Local, type, name);
    behavior_mut(owner)->local_params.push_back(id);
    return id;
}

ParamInId Module::add_target_param(BehaviorId owner, Guid type, std::string_view name) {
    if (behavior(owner) == nullptr)
        return {};
    const ParamInId id = new_param_in(owner, type, name);
    behavior_mut(owner)->target = id;
    return id;
}

LinkId Module::add_link(BehaviorId graph, IoId start, IoId end, std::int16_t initial_delay) {
    // Only a graph has links (CKBehavior::AddSubBehaviorLink: !m_GraphData). The
    // ends may be null (the CKBehaviorLink constructor; the scheduler checks).
    const Behavior* g = behavior(graph);
    if (g == nullptr || g->kind != BehaviorKind::Graph)
        return {};
    if ((start && io(start) == nullptr) || (end && io(end) == nullptr))
        return {};
    const auto index = static_cast<std::uint32_t>(links_.size());
    links_.push_back(Link{{}, 0, start, end, initial_delay});
    const LinkId id = typed<Kind::Link>(new_slot(Kind::Link, index));
    behavior_mut(graph)->links.push_back(id);
    if (start)
        io_mut(start)->links.push_back(id);
    return id;
}

OperationId Module::add_operation(BehaviorId graph, Guid operation, Guid out_type, Guid in1_type,
                                  Guid in2_type) {
    // Only a graph has operations (CKBehavior::AddParameterOperation: !m_GraphData).
    const Behavior* g = behavior(graph);
    if (g == nullptr || g->kind != BehaviorKind::Graph)
        return {};
    // Number the operation first, so its parameters can name it as owner.
    const auto index = static_cast<std::uint32_t>(operations_.size());
    operations_.push_back(Operation{{}, 0, operation, {}, {}, {}, graph});
    const OperationId id = typed<Kind::Operation>(new_slot(Kind::Operation, index));
    // Names and the PARAMOP flag as CKParameterOperation::Update sets them.
    const ParamInId in1 = new_param_in(id, in1_type, "Pin 0");
    const ParamInId in2 = new_param_in(id, in2_type, "Pin 1");
    const ParamId out = new_param(id, ParamClass::Out, out_type, "Pout 0");
    param_mut(out)->object_flags |= object_flags::ParamOutParamOp;
    Operation& op = *operation_mut(id);
    op.in1 = in1;
    op.in2 = in2;
    op.out = out;
    behavior_mut(graph)->operations.push_back(id);
    return id;
}

// CKParameterIn::SetDirectSource: a null source is allowed and unplugs the
// input; SHARED is cleared either way.
bool Module::set_direct_source(ParamInId in, ParamId source) {
    ParamIn* p = param_in_mut(in);
    if (p == nullptr || (source && param(source) == nullptr))
        return false;
    p->source = source;
    p->object_flags &= ~object_flags::ParamInShared;
    return true;
}

// CKParameterIn::ShareSourceWith: a null source is allowed; SHARED is set
// either way.
bool Module::share_source(ParamInId in, ParamInId other) {
    ParamIn* p = param_in_mut(in);
    if (p == nullptr || (other && param_in(other) == nullptr))
        return false;
    p->source = other;
    p->object_flags |= object_flags::ParamInShared;
    return true;
}

bool Module::add_destination(ParamId out, ParamId dest) {
    // A local parameter has no destinations: CKParameterLocal derives from
    // CKParameter, not CKParameterOut, so it has no m_Destinations.
    Param* p = param_mut(out);
    if (p == nullptr || p->cls != ParamClass::Out || param(dest) == nullptr)
        return false;
    p->destinations.push_back(dest);
    return true;
}

}  // namespace reck2::program
