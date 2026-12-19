#include "reck2/program/program.hpp"

#include <algorithm>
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
    if (!slot.live || slot.kind != kind || slot.generation != ref.generation)
        return NoIndex;
    return slot.index;
}

// A number for a new entry: the last freed one (its generation was raised when
// it was freed), else a new one. The caller sets the storage index.
Ref Module::new_slot(Kind kind) {
    if (!free_slots_.empty()) {
        const std::uint32_t number = free_slots_.back();
        free_slots_.pop_back();
        Slot& slot = slots_[number];
        slot.kind = kind;
        slot.live = true;
        return Ref{number, slot.generation};
    }
    const auto number = static_cast<std::uint32_t>(slots_.size());
    slots_.push_back(Slot{kind, true, FirstGeneration, 0});
    return Ref{number, FirstGeneration};
}

// Stores a new entry of kind K, reusing a freed storage index of that kind.
template <Kind K, typename T>
Id<K> Module::push(std::vector<T>& store, T value) {
    auto& free = free_storage_[static_cast<std::size_t>(K)];
    std::uint32_t index;
    if (!free.empty()) {
        index = free.back();
        free.pop_back();
        store[index] = std::move(value);
    } else {
        index = static_cast<std::uint32_t>(store.size());
        store.push_back(std::move(value));
    }
    const Ref ref = new_slot(K);
    slots_[ref.index].index = index;
    return typed<K>(ref);
}

std::uint32_t Module::generation(std::uint32_t number) const {
    return number < slots_.size() ? slots_[number].generation : 0;
}

// Restoring: each call takes the next number. Storage indices are laid out
// densely; they are not observable.
template <Kind K, typename T>
Ref Module::restore_entry(std::vector<T>& store, std::uint32_t generation, T value) {
    if (generation == 0)
        return {};
    const auto number = static_cast<std::uint32_t>(slots_.size());
    slots_.push_back(Slot{K, true, generation, static_cast<std::uint32_t>(store.size())});
    store.push_back(std::move(value));
    return Ref{number, generation};
}

Ref Module::restore(std::uint32_t generation, Behavior entry) {
    return restore_entry<Kind::Behavior>(behaviors_, generation, std::move(entry));
}

Ref Module::restore(std::uint32_t generation, Io entry) {
    return restore_entry<Kind::Io>(ios_, generation, std::move(entry));
}

Ref Module::restore(std::uint32_t generation, Link entry) {
    return restore_entry<Kind::Link>(links_, generation, std::move(entry));
}

Ref Module::restore(std::uint32_t generation, ParamIn entry) {
    return restore_entry<Kind::ParamIn>(param_ins_, generation, std::move(entry));
}

Ref Module::restore(std::uint32_t generation, Param entry) {
    return restore_entry<Kind::Param>(params_, generation, std::move(entry));
}

Ref Module::restore(std::uint32_t generation, Operation entry) {
    return restore_entry<Kind::Operation>(operations_, generation, std::move(entry));
}

Ref Module::restore(std::uint32_t generation, Prototype entry) {
    // add_prototype keeps one import per (GUID, version); so must a decoder.
    for (const Prototype& p : prototypes_) {
        if (p == entry)
            return {};
    }
    const Ref ref = restore_entry<Kind::Prototype>(prototypes_, generation, entry);
    if (ref)
        prototype_ids_.push_back(PrototypeId{ref.index, ref.generation});
    return ref;
}

bool Module::restore_free(std::uint32_t generation) {
    if (generation == 0)
        return false;
    // The kind of a freed number does not matter: the next entry sets it.
    slots_.push_back(Slot{Kind::Behavior, false, generation, 0});
    return true;
}

bool Module::set_free_order(std::vector<std::uint32_t> order) {
    std::vector<bool> seen(slots_.size(), false);
    std::size_t freed = 0;
    for (const Slot& slot : slots_)
        freed += slot.live ? 0 : 1;
    if (order.size() != freed)
        return false;
    for (const std::uint32_t number : order) {
        if (number >= slots_.size() || slots_[number].live || seen[number])
            return false;
        seen[number] = true;
    }
    free_slots_ = std::move(order);
    return true;
}

bool Module::free_entry(Ref ref) {
    const std::optional<Kind> k = kind(ref);
    if (!k || *k == Kind::Prototype)
        return false;
    Slot& slot = slots_[ref.index];
    // Drop the contents now; the storage index waits for the next entry of
    // the same kind.
    switch (*k) {
    case Kind::Behavior: behaviors_[slot.index] = {}; break;
    case Kind::Io: ios_[slot.index] = {}; break;
    case Kind::Link: links_[slot.index] = {}; break;
    case Kind::ParamIn: param_ins_[slot.index] = {}; break;
    case Kind::Param: params_[slot.index] = {}; break;
    case Kind::Operation: operations_[slot.index] = {}; break;
    case Kind::Prototype: break;
    }
    free_storage_[static_cast<std::size_t>(*k)].push_back(slot.index);
    slot.live = false;
    ++slot.generation;
    free_slots_.push_back(ref.index);
    return true;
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
    if (ref.index >= slots_.size())
        return std::nullopt;
    const Slot& slot = slots_[ref.index];
    if (!slot.live || slot.generation != ref.generation)
        return std::nullopt;
    return slot.kind;
}

BehaviorId Module::as_behavior(Ref ref) const {
    return kind(ref) == Kind::Behavior ? typed<Kind::Behavior>(ref) : BehaviorId{};
}

IoId Module::as_io(Ref ref) const {
    return kind(ref) == Kind::Io ? typed<Kind::Io>(ref) : IoId{};
}

LinkId Module::as_link(Ref ref) const {
    return kind(ref) == Kind::Link ? typed<Kind::Link>(ref) : LinkId{};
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
    if (index >= slots_.size() || !slots_[index].live)
        return {};
    return Ref{index, slots_[index].generation};
}

BehaviorId Module::root_of(BehaviorId id) const {
    if (behavior(id) == nullptr)
        return {};
    // CK can leave a parent chain dangling (UseFunction drops the children
    // list but not the children's parent), and a stale parent ends the walk.
    // The count bounds the walk should a cycle ever be built by hand.
    BehaviorId root = id;
    for (std::size_t steps = 0; steps < slots_.size(); ++steps) {
        const Behavior* b = behavior(root);
        if (behavior(b->parent) == nullptr)
            break;
        root = b->parent;
    }
    return root;
}

const WorldObject* Module::object(std::uint32_t id) const {
    const auto it = objects_.find(id);
    return id == 0 || it == objects_.end() ? nullptr : &it->second;
}

void Module::declare_object(std::uint32_t id, const WorldObject& object) {
    if (id != 0)
        objects_[id] = object;
}

void Module::forget_object(std::uint32_t id) {
    objects_.erase(id);
    scripts_.erase(id);
}

const std::vector<BehaviorId>* Module::scripts(std::uint32_t object) const {
    const auto it = scripts_.find(object);
    return it == scripts_.end() ? nullptr : &it->second;
}

std::vector<BehaviorId>& Module::scripts_mut(std::uint32_t object) {
    return scripts_[object];
}

void Module::drop_scripts(std::uint32_t object) {
    scripts_.erase(object);
}

// Structure versions.

void Module::bump(BehaviorId root) {
    if (Behavior* b = behavior_mut(root))
        ++b->structure_version;
}

void Module::touch(BehaviorId id) {
    const BehaviorId root = root_of(id);
    if (!root)
        return;
    if (batch_depth_ == 0) {
        bump(root);
        return;
    }
    if (std::find(batch_roots_.begin(), batch_roots_.end(), root) == batch_roots_.end())
        batch_roots_.push_back(root);
}

void Module::begin_batch() {
    ++batch_depth_;
}

void Module::end_batch() {
    if (batch_depth_ == 0 || --batch_depth_ > 0)
        return;
    for (const BehaviorId root : batch_roots_)
        bump(root);
    batch_roots_.clear();
}

// Floating constructors.

BehaviorId Module::new_behavior(NameView name) {
    Behavior b;
    b.name = name;
    b.object_flags = object_flags::Visible;
    b.kind = BehaviorKind::Function;
    b.flags = behavior_flags::BuildingBlock | behavior_flags::Topmost | behavior_flags::UseFunction;
    return push<Kind::Behavior>(behaviors_, std::move(b));
}

IoId Module::new_io(NameView name) {
    return push<Kind::Io>(ios_, Io{to_name(name), 0, object_flags::Visible, {}, {}});
}

LinkId Module::new_link() {
    return push<Kind::Link>(links_, Link{{}, 0, object_flags::Visible, {}, {}, 1});
}

ParamInId Module::new_param_in(Guid type, NameView name) {
    return make_param_in({}, type, name);
}

ParamId Module::new_param(ParamClass cls, Guid type, NameView name) {
    return make_param({}, cls, type, name);
}

OperationId Module::new_operation(NameView name) {
    return push<Kind::Operation>(operations_,
                                 Operation{to_name(name), 0, object_flags::Visible, {}, {}, {}, {}, {}});
}

// Constructors.

PrototypeId Module::add_prototype(Guid guid, std::uint32_t version) {
    for (std::size_t i = 0; i < prototypes_.size(); ++i) {
        if (prototypes_[i].guid == guid && prototypes_[i].version == version)
            return prototype_ids_[i];
    }
    const PrototypeId id = push<Kind::Prototype>(prototypes_, Prototype{guid, version});
    prototype_ids_.push_back(id);
    return id;
}

BehaviorId Module::add_behavior(BehaviorId parent, BehaviorKind kind, NameView name) {
    if (parent) {
        // Only a graph has children (CKBehavior::AddSubBehavior: !m_GraphData).
        const Behavior* p = behavior(parent);
        if (p == nullptr || p->kind != BehaviorKind::Graph)
            return {};
    }
    Behavior b;
    b.name = name;
    b.object_flags = object_flags::Visible;
    b.kind = kind;
    b.parent = parent;
    if (!parent)
        b.flags = behavior_flags::Topmost;
    const BehaviorId id = push<Kind::Behavior>(behaviors_, std::move(b));
    if (parent)
        behavior_mut(parent)->children.push_back(id);
    return id;
}

BehaviorId Module::add_graph(BehaviorId parent, NameView name) {
    return add_behavior(parent, BehaviorKind::Graph, name);
}

BehaviorId Module::add_block(BehaviorId parent, PrototypeId proto, NameView name) {
    if (prototype(proto) == nullptr)
        return {};
    const BehaviorId id = add_behavior(parent, BehaviorKind::Function, name);
    if (Behavior* b = behavior_mut(id)) {
        b->prototype = proto;
        b->flags |= behavior_flags::BuildingBlock | behavior_flags::UseFunction;
    }
    return id;
}

IoId Module::add_io(BehaviorId owner, std::uint32_t direction, NameView name) {
    if (behavior(owner) == nullptr)
        return {};
    const IoId id = push<Kind::Io>(ios_, Io{to_name(name), 0, object_flags::Visible | direction, owner, {}});
    Behavior& b = *behavior_mut(owner);
    (direction == object_flags::IoIn ? b.inputs : b.outputs).push_back(id);
    return id;
}

IoId Module::add_input(BehaviorId owner, NameView name) {
    return add_io(owner, object_flags::IoIn, name);
}

IoId Module::add_output(BehaviorId owner, NameView name) {
    return add_io(owner, object_flags::IoOut, name);
}

ParamInId Module::make_param_in(Ref owner, Guid type, NameView name) {
    return push<Kind::ParamIn>(param_ins_, ParamIn{to_name(name), 0, object_flags::Visible, type, owner, {}});
}

ParamId Module::make_param(Ref owner, ParamClass cls, Guid type, NameView name) {
    return push<Kind::Param>(params_, Param{to_name(name), 0, object_flags::Visible, cls, type, owner, {}});
}

ParamInId Module::add_input_param(BehaviorId owner, Guid type, NameView name) {
    if (behavior(owner) == nullptr)
        return {};
    const ParamInId id = make_param_in(owner, type, name);
    behavior_mut(owner)->input_params.push_back(id);
    return id;
}

ParamId Module::add_output_param(BehaviorId owner, Guid type, NameView name) {
    if (behavior(owner) == nullptr)
        return {};
    const ParamId id = make_param(owner, ParamClass::Out, type, name);
    behavior_mut(owner)->output_params.push_back(id);
    return id;
}

ParamId Module::add_local_param(BehaviorId owner, Guid type, NameView name) {
    if (behavior(owner) == nullptr)
        return {};
    const ParamId id = make_param(owner, ParamClass::Local, type, name);
    behavior_mut(owner)->local_params.push_back(id);
    return id;
}

ParamInId Module::add_target_param(BehaviorId owner, Guid type, NameView name) {
    if (behavior(owner) == nullptr)
        return {};
    const ParamInId id = make_param_in(owner, type, name);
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
    const LinkId id = push<Kind::Link>(links_, Link{{}, 0, object_flags::Visible, start, end, initial_delay});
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
    const OperationId id = push<Kind::Operation>(
        operations_, Operation{{}, 0, object_flags::Visible, operation, {}, {}, {}, graph});
    // Names (shared, as SetName(name, TRUE) leaves them) and the PARAMOP flag
    // as CKParameterOperation::Update sets them.
    const ParamInId in1 = make_param_in(id, in1_type, "Pin 0");
    const ParamInId in2 = make_param_in(id, in2_type, "Pin 1");
    const ParamId out = make_param(id, ParamClass::Out, out_type, "Pout 0");
    param_in_mut(in1)->object_flags |= object_flags::NameShared;
    param_in_mut(in2)->object_flags |= object_flags::NameShared;
    param_mut(out)->object_flags |= object_flags::ParamOutParamOp | object_flags::NameShared;
    Operation& op = *operation_mut(id);
    op.in1 = in1;
    op.in2 = in2;
    op.out = out;
    behavior_mut(graph)->operations.push_back(id);
    return id;
}

// CKParameterIn::SetDirectSource: a null source is allowed and unplugs the
// input; SHARED is cleared either way.
bool Module::set_source_raw(ParamInId in, ParamId source) {
    ParamIn* p = param_in_mut(in);
    if (p == nullptr || (source && param(source) == nullptr))
        return false;
    p->source = source;
    p->object_flags &= ~object_flags::ParamInShared;
    return true;
}

// CKParameterIn::ShareSourceWith: a null source is allowed; SHARED is set
// either way.
bool Module::share_source_raw(ParamInId in, ParamInId other) {
    ParamIn* p = param_in_mut(in);
    if (p == nullptr || (other && param_in(other) == nullptr))
        return false;
    p->source = other;
    p->object_flags |= object_flags::ParamInShared;
    return true;
}

bool Module::add_destination_raw(ParamId out, ParamId dest) {
    // A local parameter has no destinations: CKParameterLocal derives from
    // CKParameter, not CKParameterOut, so it has no m_Destinations.
    Param* p = param_mut(out);
    if (p == nullptr || p->cls != ParamClass::Out || param(dest) == nullptr)
        return false;
    p->destinations.push_back(dest);
    return true;
}

}  // namespace reck2::program
