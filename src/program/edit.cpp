#include "reck2/program/edit.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>

#include "reck2/program/flags.hpp"
#include "reck2/program/sort.hpp"

// Every function here follows the Ballanced CK2 method named in edit.hpp
// (CK2/src/CKBehavior.cpp, CKBehaviorIO.cpp, CKBehaviorLink.cpp,
// CKParameter*.cpp, CKBeObject.cpp, CKContext.cpp, CKObjectManager.cpp,
// CKDependencies.cpp). Comments name the method where the code alone does not.

namespace reck2::program {

namespace {

bool is_graph(const Behavior* b) {
    return b != nullptr && b->kind == BehaviorKind::Graph;
}

bool is_block(const Behavior* b) {
    return b != nullptr && b->kind == BehaviorKind::Function;
}

// XArray::AddIfNotHere / Remove: append when missing; remove the first match.
template <typename T>
bool add_if_not_here(std::vector<T>& v, T x) {
    if (std::find(v.begin(), v.end(), x) != v.end())
        return false;
    v.push_back(x);
    return true;
}

template <typename T>
bool remove_first(std::vector<T>& v, T x) {
    const auto it = std::find(v.begin(), v.end(), x);
    if (it == v.end())
        return false;
    v.erase(it);
    return true;
}

template <typename T>
T take_at(std::vector<T>& v, std::size_t pos) {
    const T x = v[pos];
    v.erase(v.begin() + static_cast<std::ptrdiff_t>(pos));
    return x;
}

// CKBehavior::BehaviorPrioritySort: higher priority first, computed as CK
// computes it (beh2 - beh1 in 32-bit int, which wraps in CK's build); a missing
// behaviour compares equal.
int priority_sort(const Module& m, BehaviorId a, BehaviorId b) {
    const Behavior* x = m.behavior(a);
    const Behavior* y = m.behavior(b);
    if (x == nullptr || y == nullptr)
        return 0;
    return static_cast<int>(static_cast<std::uint32_t>(y->priority) - static_cast<std::uint32_t>(x->priority));
}

// The children of `graph`, by priority. XArray::Sort, so the sort RECK2_SORT picks.
void sort_subs_of(Module& m, BehaviorId graph) {
    Behavior* g = m.behavior_mut(graph);
    if (!is_graph(g))
        return;
    std::vector<BehaviorId> subs = std::move(g->children);
    ck_qsort(subs, [&m](BehaviorId a, BehaviorId b) { return priority_sort(m, a, b); });
    m.behavior_mut(graph)->children = std::move(subs);
}

// CKBeObject::SortScripts.
void sort_scripts(Module& m, std::uint32_t object) {
    if (m.scripts(object) == nullptr)
        return;
    std::vector<BehaviorId> list = std::move(m.scripts_mut(object));
    bubble_sort(list, [&m](BehaviorId a, BehaviorId b) { return priority_sort(m, a, b); });
    m.scripts_mut(object) = std::move(list);
}

// CKBehavior::GetOwner: the owner CK_ID when the object exists, else 0.
std::uint32_t owner_of(const Module& m, const Behavior& b) {
    return m.object(b.owner_object) != nullptr ? b.owner_object : 0;
}

// The compatible class a graph gets from its children (RemoveSubBehavior,
// UseTarget): the most derived class among children without a target,
// starting from CKCID_BEOBJECT.
std::uint32_t compatible_class_of_subs(const Module& m, const Behavior& g) {
    std::uint32_t cid = ClassIdBeObject;
    for (const BehaviorId c : g.children) {
        const Behavior* sub = m.behavior(c);
        if (sub != nullptr && !sub->target && m.classes().is_child_of(sub->compatible_class, cid))
            cid = sub->compatible_class;
    }
    return cid;
}

// The behaviour whose root an entry belongs to, for structure versions.
BehaviorId owner_behavior(const Module& m, Ref ref) {
    switch (m.kind(ref).value_or(Kind::Prototype)) {
    case Kind::Behavior:
        return m.as_behavior(ref);
    case Kind::Io:
        return m.io(m.as_io(ref))->owner;
    case Kind::Link: {
        const Link* l = m.link(m.as_link(ref));
        const Io* io = m.io(l->start);
        if (io == nullptr)
            io = m.io(l->end);
        return io != nullptr ? io->owner : BehaviorId{};
    }
    case Kind::ParamIn:
    case Kind::Param: {
        const Ref owner = m.kind(ref) == Kind::ParamIn ? m.param_in(m.as_param_in(ref))->owner
                                                       : m.param(m.as_param(ref))->owner;
        if (const Operation* op = m.operation(m.as_operation(owner)))
            return op->owner;
        return m.as_behavior(owner);
    }
    case Kind::Operation:
        return m.operation(m.as_operation(ref))->owner;
    case Kind::Prototype:
        break;
    }
    return {};
}

}  // namespace

void touch_entry(Module& m, Ref ref) {
    m.touch(owner_behavior(m, ref));
}

namespace {

// The type a "myself" local takes under `owner` (SetAsMyselfParameter): the
// owning behaviour's object's type, CKPGUID_BEOBJECT without one.
Guid myself_type(const Module& m, Ref owner) {
    if (const Behavior* b = m.behavior(m.as_behavior(owner))) {
        if (const WorldObject* o = m.object(b->owner_object))
            return o->this_type;
    }
    return ParamTypeBeObject;
}

// CKParameterLocal::SetOwner: the owner, then a "myself" local retypes.
void set_local_owner(Module& m, ParamId local, Ref owner) {
    Param* p = m.param_mut(local);
    p->owner = owner;
    if ((p->object_flags & object_flags::ParamThis) != 0)
        p->type = myself_type(m, owner);
}

std::vector<IoId>& io_list(Behavior& b, IoDirection dir) {
    return dir == IoDirection::In ? b.inputs : b.outputs;
}

PrototypeId import_for(Module& m, Guid guid, std::uint32_t version) {
    return guid == Guid{} && version == 0 ? PrototypeId{} : m.add_prototype(guid, version);
}

Guid prototype_guid(const Module& m, const Behavior& b) {
    const Prototype* p = m.prototype(b.prototype);
    return p != nullptr ? p->guid : Guid{};
}

std::uint32_t prototype_version(const Module& m, const Behavior& b) {
    const Prototype* p = m.prototype(b.prototype);
    return p != nullptr ? p->version : 0;
}

bool valid_owner(const Module& m, Ref owner) {
    const std::optional<Kind> k = m.kind(owner);
    return !owner || k == Kind::Behavior || k == Kind::Operation;
}

bool set_owner_impl(Module& m, BehaviorId id, std::uint32_t object, std::size_t depth);

// CKBehavior::SetSubBehaviorOwner. The depth bound only guards a graph built
// to contain itself, where CK would recurse without end.
bool set_sub_owner_impl(Module& m, BehaviorId id, std::uint32_t object, std::size_t depth) {
    const Behavior* b = m.behavior(id);
    if (!is_graph(b) || depth > m.entry_count())
        return true;
    const std::vector<BehaviorId> subs = b->children;
    for (const BehaviorId sub : subs) {
        if (m.behavior(sub) != nullptr)
            set_owner_impl(m, sub, object, depth + 1);
    }
    return true;
}

// CKBehavior::SetOwner without the callbacks.
bool set_owner_impl(Module& m, BehaviorId id, std::uint32_t object, std::size_t depth) {
    Behavior* b = m.behavior_mut(id);
    const std::uint32_t current = owner_of(m, *b);
    const std::uint32_t target = m.object(object) != nullptr ? object : 0;
    if (current == target)
        return set_sub_owner_impl(m, id, current, depth);
    b->owner_object = target;
    const std::vector<ParamId> locals = b->local_params;
    for (const ParamId local : locals) {
        if (m.param(local) != nullptr)
            set_local_owner(m, local, id);
    }
    return set_sub_owner_impl(m, id, target, depth);
}

// CKObject::SetName(Name, shared) (CKObject.cpp): a NULL name clears NAMESHARED. Whether anything is another now.
bool set_name(Name& field, std::uint32_t& flags, NameView value, bool shared) {
    Name name = to_name(value);
    const std::uint32_t mark = value && shared ? object_flags::NameShared : 0;
    if (name == field && (flags & object_flags::NameShared) == mark)
        return false;
    field = std::move(name);
    flags = (flags & ~object_flags::NameShared) | mark;
    return true;
}

}  // namespace

// --------------------------------------------------------------- any entry

bool set_name(Module& m, Ref entry, NameView name, bool shared) {
    const std::optional<Kind> kind = m.kind(entry);
    if (!kind)
        return false;
    bool changed = false;
    switch (*kind) {
    case Kind::Behavior: {
        Behavior& b = *m.behavior_mut(m.as_behavior(entry));
        changed = set_name(b.name, b.object_flags, name, shared);
        break;
    }
    case Kind::Io: {
        Io& io = *m.io_mut(m.as_io(entry));
        changed = set_name(io.name, io.object_flags, name, shared);
        break;
    }
    case Kind::Link: {
        Link& l = *m.link_mut(m.as_link(entry));
        changed = set_name(l.name, l.object_flags, name, shared);
        break;
    }
    case Kind::ParamIn: {
        ParamIn& p = *m.param_in_mut(m.as_param_in(entry));
        changed = set_name(p.name, p.object_flags, name, shared);
        break;
    }
    case Kind::Param: {
        Param& p = *m.param_mut(m.as_param(entry));
        changed = set_name(p.name, p.object_flags, name, shared);
        break;
    }
    case Kind::Operation: {
        Operation& o = *m.operation_mut(m.as_operation(entry));
        changed = set_name(o.name, o.object_flags, name, shared);
        break;
    }
    case Kind::Prototype:
        return false;
    }
    if (changed)
        touch_entry(m, entry);
    return true;
}

namespace {

std::uint32_t* object_flags_field(Module& m, Ref ref) {
    switch (m.kind(ref).value_or(Kind::Prototype)) {
    case Kind::Behavior: return &m.behavior_mut(m.as_behavior(ref))->object_flags;
    case Kind::Io: return &m.io_mut(m.as_io(ref))->object_flags;
    case Kind::Link: return &m.link_mut(m.as_link(ref))->object_flags;
    case Kind::ParamIn: return &m.param_in_mut(m.as_param_in(ref))->object_flags;
    case Kind::Param: return &m.param_mut(m.as_param(ref))->object_flags;
    case Kind::Operation: return &m.operation_mut(m.as_operation(ref))->object_flags;
    case Kind::Prototype: break;
    }
    return nullptr;
}

}  // namespace

bool set_object_flags(Module& m, Ref entry, std::uint32_t mask, std::uint32_t bits) {
    std::uint32_t* const field = object_flags_field(m, entry);
    if (field == nullptr)
        return false;
    const std::uint32_t flags = (*field & ~mask) | (bits & mask);
    if (flags != *field) {
        *field = flags;
        touch_entry(m, entry);
    }
    return true;
}

// ---------------------------------------------------------------- behaviour

bool add_sub_behavior(Module& m, BehaviorId graph, BehaviorId child) {
    const Behavior* g = m.behavior(graph);
    const Behavior* c = m.behavior(child);
    if (!is_graph(g) || c == nullptr || graph == child)
        return false;
    const std::uint32_t owner = owner_of(m, *g);
    if (!c->target && owner != 0 && !m.classes().is_child_of(m.object(owner)->class_id, c->compatible_class))
        return false;

    Batch batch(m);
    m.touch(child);
    // The child is not taken out of an old parent's list (CK does not either).
    m.behavior_mut(child)->parent = graph;
    set_owner_impl(m, child, owner, 0);
    list_sub_behavior(m, graph, child);
    return true;
}

void list_sub_behavior(Module& m, BehaviorId graph, BehaviorId child) {
    Batch batch(m);
    m.touch(child);
    m.behavior_mut(child)->flags &= ~behavior_flags::Topmost;
    add_if_not_here(m.behavior_mut(graph)->children, child);
    sort_subs_of(m, graph);
    const Behavior& sub = *m.behavior(child);
    Behavior& parent = *m.behavior_mut(graph);
    if (!sub.target && m.classes().is_child_of(sub.compatible_class, parent.compatible_class))
        parent.compatible_class = sub.compatible_class;
    m.touch(graph);
}

BehaviorId remove_sub_behavior(Module& m, BehaviorId graph, std::size_t pos) {
    Behavior* g = m.behavior_mut(graph);
    if (!is_graph(g) || pos >= g->children.size() || m.behavior(g->children[pos]) == nullptr)
        return {};
    Batch batch(m);
    m.touch(graph);
    const BehaviorId removed = take_at(g->children, pos);
    Behavior& r = *m.behavior_mut(removed);
    r.flags |= behavior_flags::Topmost;
    r.parent = {};
    // CK2.dll: an emptied graph goes back to CKCID_BEOBJECT; otherwise the
    // class is recomputed only when the removed child had the graph's class.
    if (g->children.empty())
        g->compatible_class = ClassIdBeObject;
    else if (r.compatible_class == g->compatible_class)
        g->compatible_class = compatible_class_of_subs(m, *g);
    m.touch(removed);
    return removed;
}

BehaviorId remove_sub_behavior(Module& m, BehaviorId graph, BehaviorId child) {
    const Behavior* g = m.behavior(graph);
    if (!is_graph(g))
        return {};
    const auto it = std::find(g->children.begin(), g->children.end(), child);
    if (it == g->children.end())
        return {};
    return remove_sub_behavior(m, graph, static_cast<std::size_t>(it - g->children.begin()));
}

bool init_from_prototype(Module& m, BehaviorId block, PrototypeId import, const PrototypeDesc& proto) {
    if (!is_block(m.behavior(block)) || m.prototype(import) == nullptr)
        return false;
    Batch batch(m);
    m.touch(block);
    // The block, its IOs and its parameters are named with SetName(name, TRUE)
    // (CKBehavior::InitFromPrototype): NAMESHARED set, or cleared for a NULL
    // description name.
    {
        Behavior& b = *m.behavior_mut(block);
        set_name(b.name, b.object_flags, proto.name, true);
    }
    init_fct_ptr_from_prototype(m, block, import, proto);
    Behavior& b = *m.behavior_mut(block);
    b.prototype = import;  // m_Guid, and m_Version from the object declaration
    b.flags = (b.flags & ~behavior_flags::Script) | behavior_flags::BuildingBlock;  // SetType(BASE)
    b.compatible_class = proto.apply_to;

    // CreateInput(NULL), then the name and the direction bits of the
    // description; likewise outputs.
    const auto add_ios = [&](IoDirection dir, const std::vector<IoDesc>& descs) {
        for (const IoDesc& d : descs) {
            const IoId id = create_io(m, block, dir, std::nullopt);
            Io& io = *m.io_mut(id);
            set_name(io.name, io.object_flags, d.name, true);
            io.object_flags = (d.flags | (io.object_flags & ~object_flags::IoTypeMask)) &
                              object_flags::program_mask(Kind::Io);
        }
    };
    add_ios(IoDirection::In, proto.inputs);
    add_ios(IoDirection::Out, proto.outputs);
    for (const ParamDesc& d : proto.input_params) {
        ParamIn& p = *m.param_in_mut(create_input_param(m, block, d.type, std::nullopt));
        set_name(p.name, p.object_flags, d.name, true);
    }
    for (const ParamDesc& d : proto.output_params) {
        Param& p = *m.param_mut(create_output_param(m, block, d.type, std::nullopt));
        set_name(p.name, p.object_flags, d.name, true);
    }
    for (const ParamDesc& d : proto.local_params) {
        Param& p = *m.param_mut(create_local_param(m, block, d.type, std::nullopt));
        set_name(p.name, p.object_flags, d.name, true);
    }
    return true;
}

bool use_graph(Module& m, BehaviorId id) {
    Behavior* b = m.behavior_mut(id);
    if (b == nullptr)
        return false;
    Batch batch(m);
    m.touch(id);
    // The block data goes; graph data is created empty if missing.
    b->kind = BehaviorKind::Graph;
    b->prototype = {};
    b->binding = {};
    b->function = {};
    b->callback = {};
    b->flags &= ~(behavior_flags::BuildingBlock | behavior_flags::UseFunction);
    return true;
}

bool use_function(Module& m, BehaviorId id) {
    Behavior* b = m.behavior_mut(id);
    if (b == nullptr)
        return false;
    Batch batch(m);
    m.touch(id);
    // The graph data goes: its lists are dropped, the entries in them stay
    // and keep their parent and owner. Block data is created empty if missing.
    b->kind = BehaviorKind::Function;
    b->children.clear();
    b->links.clear();
    b->operations.clear();
    b->flags |= behavior_flags::BuildingBlock | behavior_flags::UseFunction;
    return true;
}

bool set_function(Module& m, BehaviorId block, Kernel function) {
    Behavior* b = m.behavior_mut(block);
    if (!is_block(b))
        return false;
    b->function = function;
    m.touch(block);
    return true;
}

bool set_callback_function(Module& m, BehaviorId block, Kernel callback) {
    Behavior* b = m.behavior_mut(block);
    if (!is_block(b))
        return false;
    b->callback = callback;
    m.touch(block);
    return true;
}

bool init_fct_ptr_from_prototype(Module& m, BehaviorId block, PrototypeId import, const PrototypeDesc& proto) {
    Behavior* b = m.behavior_mut(block);
    if (!is_block(b) || m.prototype(import) == nullptr)
        return false;
    Batch batch(m);
    m.touch(block);
    b->binding = import;
    b->callback = proto.has_callback ? Kernel{import, 0} : Kernel{};
    b->flags |= (proto.behavior_flags | behavior_flags::BuildingBlock) & behavior_flags::ProgramMask;
    if ((proto.behavior_flags & behavior_flags::Locked) != 0) {
        // LOCKED climbs to every parent graph.
        BehaviorId up = b->parent;
        for (std::size_t steps = 0; steps < m.entry_count(); ++steps) {
            Behavior* p = m.behavior_mut(up);
            if (p == nullptr)
                break;
            p->flags |= behavior_flags::Locked;
            up = p->parent;
        }
    } else {
        b->flags &= ~behavior_flags::Locked;
    }
    if (proto.has_function) {
        m.behavior_mut(block)->function = Kernel{import, 0};
        use_function(m, block);
    }
    return true;
}

bool init_fct_ptr_from_guid(Module& m, BehaviorId block, PrototypeId import, const PrototypeDesc& proto) {
    Behavior* b = m.behavior_mut(block);
    const Prototype* p = m.prototype(import);
    if (!is_block(b) || p == nullptr || p->guid == Guid{})
        return false;
    Batch batch(m);
    b->prototype = import_for(m, p->guid, prototype_version(m, *b));  // m_Guid only
    return init_fct_ptr_from_prototype(m, block, import, proto);
}

bool set_type(Module& m, BehaviorId id, BehaviorType type) {
    Behavior* b = m.behavior_mut(id);
    if (b == nullptr)
        return false;
    using namespace behavior_flags;
    switch (type) {
    case BehaviorType::Script: b->flags |= Script; break;
    case BehaviorType::Base: b->flags = (b->flags & ~Script) | BuildingBlock; break;
    case BehaviorType::Behavior: b->flags &= ~(Script | BuildingBlock); break;
    }
    m.touch(id);
    return true;
}

bool set_as_targetable(Module& m, BehaviorId id, bool targetable) {
    if (m.behavior(id) == nullptr)
        return false;
    Batch batch(m);
    if (!targetable)
        use_target(m, id, false, {});
    Behavior& b = *m.behavior_mut(id);
    if (targetable)
        b.flags |= behavior_flags::Targetable;
    else
        b.flags &= ~behavior_flags::Targetable;
    m.touch(id);
    return true;
}

bool set_compatible_class_id(Module& m, BehaviorId id, std::uint32_t cid) {
    Behavior* b = m.behavior_mut(id);
    if (b == nullptr)
        return false;
    b->compatible_class = cid;
    m.touch(id);
    return true;
}

bool set_version(Module& m, BehaviorId block, std::uint32_t version) {
    Behavior* b = m.behavior_mut(block);
    if (!is_block(b))
        return false;
    b->prototype = import_for(m, prototype_guid(m, *b), version);
    m.touch(block);
    return true;
}

bool set_prototype_guid(Module& m, BehaviorId block, Guid guid) {
    Behavior* b = m.behavior_mut(block);
    if (!is_block(b))
        return false;
    b->prototype = import_for(m, guid, prototype_version(m, *b));
    m.touch(block);
    return true;
}

bool use_target(Module& m, BehaviorId id, bool use, Guid type) {
    Behavior* b = m.behavior_mut(id);
    if (b == nullptr)
        return false;
    if (!use) {
        if (b->target) {
            Batch batch(m);
            m.touch(id);
            const ParamInId target = b->target;
            if (m.param_in(target) != nullptr) {
                const Ref going[] = {target};
                destroy(m, going, false);  // CK_DESTROY_NONOTIFY
            }
            Behavior& self = *m.behavior_mut(id);
            self.target = {};
            // The parent may take this behaviour's class back.
            if (Behavior* parent = m.behavior_mut(self.parent)) {
                if (m.classes().is_child_of(self.compatible_class, parent->compatible_class))
                    parent->compatible_class = self.compatible_class;
            }
        }
        return true;
    }
    if ((b->flags & behavior_flags::Targetable) == 0)
        return false;
    if (!b->target) {
        Batch batch(m);
        m.touch(id);
        set_target_parameter(m, id, m.new_param_in(type, "Target"));
    }
    return true;
}

bool set_target_parameter(Module& m, BehaviorId id, ParamInId target) {
    Behavior* b = m.behavior_mut(id);
    ParamIn* in = m.param_in_mut(target);
    if (b == nullptr || b->target || in == nullptr)
        return false;
    in->owner = id;
    b->target = target;
    // This behaviour no longer constrains the owner class: recompute the
    // parent's from the children without a target.
    if (Behavior* parent = m.behavior_mut(b->parent))
        parent->compatible_class = compatible_class_of_subs(m, *parent);
    m.touch(id);
    return true;
}

ParamInId replace_target_parameter(Module& m, BehaviorId id, ParamInId target) {
    Behavior* b = m.behavior_mut(id);
    if (b == nullptr || !b->target || m.param_in(target) == nullptr)
        return {};
    const ParamInId old = b->target;
    b->target = target;
    m.param_in_mut(target)->owner = id;
    m.touch(id);
    return m.param_in(old) != nullptr ? old : ParamInId{};
}

ParamInId remove_target_parameter(Module& m, BehaviorId id) {
    Behavior* b = m.behavior_mut(id);
    if (b == nullptr)
        return {};
    const ParamInId old = b->target;
    if (old) {
        b->target = {};
        m.touch(id);
    }
    return m.param_in(old) != nullptr ? old : ParamInId{};
}

void sort_subs(Module& m, BehaviorId graph) {
    sort_subs_of(m, graph);
    m.touch(graph);
}

bool set_priority(Module& m, BehaviorId id, std::int32_t priority) {
    Behavior* b = m.behavior_mut(id);
    if (b == nullptr)
        return false;
    Batch batch(m);
    m.touch(id);
    b->priority = priority;
    if (m.behavior(b->parent) != nullptr) {
        sort_subs_of(m, b->parent);
    } else if (const std::uint32_t owner = owner_of(m, *b);
               owner != 0 && (b->flags & behavior_flags::Script) != 0) {
        sort_scripts(m, owner);
    }
    return true;
}

bool set_flags(Module& m, BehaviorId id, std::uint32_t flags) {
    Behavior* b = m.behavior_mut(id);
    if (b == nullptr)
        return false;
    const std::uint32_t program = flags & behavior_flags::ProgramMask;
    if (program != b->flags) {
        b->flags = program;
        m.touch(id);
    }
    return true;
}

bool modify_flags(Module& m, BehaviorId id, std::uint32_t add, std::uint32_t remove) {
    const Behavior* b = m.behavior(id);
    if (b == nullptr)
        return false;
    return set_flags(m, id, (b->flags | add) & ~remove);
}

bool set_owner(Module& m, BehaviorId id, std::uint32_t object) {
    if (m.behavior(id) == nullptr)
        return false;
    Batch batch(m);
    m.touch(id);
    return set_owner_impl(m, id, object, 0);
}

bool set_sub_behavior_owner(Module& m, BehaviorId id, std::uint32_t object) {
    if (m.behavior(id) == nullptr)
        return false;
    Batch batch(m);
    m.touch(id);
    return set_sub_owner_impl(m, id, m.object(object) != nullptr ? object : 0, 0);
}

bool set_child_order(Module& m, BehaviorId graph, std::span<const BehaviorId> order) {
    Behavior* g = m.behavior_mut(graph);
    if (!is_graph(g) || !std::is_permutation(order.begin(), order.end(), g->children.begin(), g->children.end()))
        return false;
    g->children.assign(order.begin(), order.end());
    m.touch(graph);
    return true;
}

// ---------------------------------------------------------------------- IO

IoId create_io(Module& m, BehaviorId owner, IoDirection dir, NameView name) {
    if (m.behavior(owner) == nullptr)
        return {};
    const IoId id = m.new_io(name);
    Io& io = *m.io_mut(id);
    // A dynamic behaviour creates dynamic IOs (CK_OBJECTCREATION_DYNAMIC).
    if ((m.behavior(owner)->object_flags & object_flags::Dynamic) == object_flags::Dynamic)
        io.object_flags |= object_flags::Dynamic;
    add_io(m, owner, dir, id);
    return id;
}

bool add_io(Module& m, BehaviorId owner, IoDirection dir, IoId id) {
    Behavior* b = m.behavior_mut(owner);
    Io* io = m.io_mut(id);
    if (b == nullptr || io == nullptr)
        return false;
    io->owner = owner;
    io->object_flags = (io->object_flags & ~object_flags::IoTypeMask) |
                       (dir == IoDirection::In ? object_flags::IoIn : object_flags::IoOut);
    io_list(*b, dir).push_back(id);
    m.touch(owner);
    return true;
}

IoId remove_io(Module& m, BehaviorId owner, IoDirection dir, std::size_t pos) {
    Behavior* b = m.behavior_mut(owner);
    if (b == nullptr)
        return {};
    std::vector<IoId>& list = io_list(*b, dir);
    // A slot holding NULL (ReplaceInput with NULL) cannot be removed: CK's
    // RemoveInput returns NULL before RemoveAt. A stale handle is CK's
    // dangling pointer, which is not NULL: it is removed and returned.
    if (pos >= list.size() || !list[pos])
        return {};
    const IoId io = take_at(list, pos);
    m.touch(owner);
    return io;
}

bool delete_io(Module& m, BehaviorId owner, IoDirection dir, std::size_t pos) {
    Batch batch(m);
    const IoId io = remove_io(m, owner, dir, pos);
    if (!io)
        return false;
    const Ref going[] = {io};
    destroy(m, going, true);
    return true;
}

IoId replace_io(Module& m, BehaviorId owner, IoDirection dir, std::size_t pos, IoId io) {
    Behavior* b = m.behavior_mut(owner);
    if (b == nullptr || (io && m.io(io) == nullptr))
        return {};
    std::vector<IoId>& list = io_list(*b, dir);
    if (pos >= list.size())
        return {};
    const IoId old = list[pos];
    list[pos] = io;
    m.touch(owner);
    return old;
}

bool set_io_type(Module& m, IoId id, std::uint32_t type) {
    Io* io = m.io_mut(id);
    if (io == nullptr)
        return false;
    const std::uint32_t flags =
        ((io->object_flags & ~object_flags::IoTypeMask) | type) & object_flags::program_mask(Kind::Io);
    if (flags != io->object_flags) {
        io->object_flags = flags;
        m.touch(io->owner);
    }
    return true;
}

// CKBehaviorIO::SetOldFlags: IOMASK cleared, then 0x01 -> IN, 0x02 -> OUT,
// 0x100 -> ACTIVE (state, not kept here).
bool set_io_old_flags(Module& m, IoId id, std::uint32_t old_flags) {
    Io* io = m.io_mut(id);
    if (io == nullptr)
        return false;
    std::uint32_t flags = io->object_flags & ~object_flags::IoMask;
    if ((old_flags & 0x01) != 0)
        flags |= object_flags::IoIn;
    if ((old_flags & 0x02) != 0)
        flags |= object_flags::IoOut;
    flags &= object_flags::program_mask(Kind::Io);
    if (flags != io->object_flags) {
        io->object_flags = flags;
        m.touch(io->owner);
    }
    return true;
}

bool set_io_owner(Module& m, IoId id, BehaviorId owner) {
    Io* io = m.io_mut(id);
    if (io == nullptr || (owner && m.behavior(owner) == nullptr))
        return false;
    Batch batch(m);
    m.touch(io->owner);
    io->owner = owner;
    m.touch(owner);
    return true;
}

// -------------------------------------------------------------------- links

bool add_sub_behavior_link(Module& m, BehaviorId graph, LinkId link) {
    Behavior* g = m.behavior_mut(graph);
    if (!is_graph(g) || m.link(link) == nullptr)
        return false;
    // CK also clears the link's "in delayed list" bit: state (state/edits.hpp).
    if (add_if_not_here(g->links, link))
        m.touch(graph);
    return true;
}

// The link stays in its start IO's list (CK removes it only from the graph's
// links and its active-link list; the latter is state, state/edits.hpp).
LinkId remove_sub_behavior_link(Module& m, BehaviorId graph, std::size_t pos) {
    Behavior* g = m.behavior_mut(graph);
    if (!is_graph(g) || pos >= g->links.size())
        return {};
    const LinkId link = take_at(g->links, pos);
    m.touch(graph);
    return link;
}

LinkId remove_sub_behavior_link(Module& m, BehaviorId graph, LinkId link) {
    Behavior* g = m.behavior_mut(graph);
    if (!is_graph(g) || !remove_first(g->links, link))
        return {};
    m.touch(graph);
    return link;
}

bool set_link_start(Module& m, LinkId id, IoId start) {
    Link* l = m.link_mut(id);
    if (l == nullptr || m.io(start) == nullptr)
        return false;
    Batch batch(m);
    if (Io* old = m.io_mut(l->start)) {
        remove_first(old->links, id);
        m.touch(old->owner);
    }
    l->start = start;
    add_if_not_here(m.io_mut(start)->links, id);
    m.touch(m.io(start)->owner);
    return true;
}

bool set_link_end(Module& m, LinkId id, IoId end) {
    Link* l = m.link_mut(id);
    if (l == nullptr || m.io(end) == nullptr)
        return false;
    Batch batch(m);
    touch_entry(m, id);
    l->end = end;
    m.touch(m.io(end)->owner);
    return true;
}

bool set_link_delay(Module& m, LinkId id, std::int32_t delay) {
    Link* l = m.link_mut(id);
    if (l == nullptr)
        return false;
    l->initial_delay = static_cast<std::int16_t>(delay);  // int stored into a short
    touch_entry(m, id);
    return true;
}

bool set_link_flags(Module& m, LinkId id, std::uint32_t flags) {
    Link* l = m.link_mut(id);
    if (l == nullptr)
        return false;
    constexpr std::uint32_t LinkMask = object_flags::LinkReserved | object_flags::LinkActivatedLastFrame;
    const std::uint32_t program = ((l->object_flags & ~LinkMask) | flags) & object_flags::program_mask(Kind::Link);
    if (program != l->object_flags) {
        l->object_flags = program;
        touch_entry(m, id);
    }
    return true;
}

// --------------------------------------------------------------- parameters

ParamInId create_input_param(Module& m, BehaviorId b, Guid type, NameView name) {
    const ParamInId id = m.add_input_param(b, type, name);
    if (id)
        m.touch(b);
    return id;
}

// The new parameter gets its owner even when `pos` is out of range and
// XArray::Insert leaves the list alone.
ParamInId insert_input_param(Module& m, BehaviorId b, std::ptrdiff_t pos, Guid type, NameView name) {
    if (m.behavior(b) == nullptr)
        return {};
    const ParamInId id = m.new_param_in(type, name);
    m.param_in_mut(id)->owner = b;
    export_input_param_at(m, b, pos, id);
    return id;
}

bool add_input_param(Module& m, BehaviorId b, ParamInId in) {
    if (m.behavior(b) == nullptr || m.param_in(in) == nullptr)
        return false;
    Batch batch(m);
    touch_entry(m, in);
    m.behavior_mut(b)->input_params.push_back(in);
    m.param_in_mut(in)->owner = b;
    m.touch(b);
    return true;
}

ParamId create_output_param(Module& m, BehaviorId b, Guid type, NameView name) {
    const ParamId id = m.add_output_param(b, type, name);
    if (id)
        m.touch(b);
    return id;
}

ParamId insert_output_param(Module& m, BehaviorId b, std::ptrdiff_t pos, Guid type, NameView name) {
    if (m.behavior(b) == nullptr)
        return {};
    const ParamId id = m.new_param(ParamClass::Out, type, name);
    m.param_mut(id)->owner = b;
    export_output_param_at(m, b, pos, id);
    return id;
}

bool add_output_param(Module& m, BehaviorId b, ParamId out) {
    const Param* p = m.param(out);
    if (m.behavior(b) == nullptr || p == nullptr || p->cls != ParamClass::Out)
        return false;
    Batch batch(m);
    touch_entry(m, out);
    m.behavior_mut(b)->output_params.push_back(out);
    m.param_mut(out)->owner = b;
    m.touch(b);
    return true;
}

ParamId create_local_param(Module& m, BehaviorId b, Guid type, NameView name) {
    const ParamId id = m.add_local_param(b, type, name);
    if (id)
        m.touch(b);
    return id;
}

bool add_local_param(Module& m, BehaviorId b, ParamId local) {
    const Param* p = m.param(local);
    if (m.behavior(b) == nullptr || p == nullptr || p->cls != ParamClass::Local)
        return false;
    Batch batch(m);
    touch_entry(m, local);
    m.behavior_mut(b)->local_params.push_back(local);
    set_local_owner(m, local, b);
    m.touch(b);
    return true;
}

ParamInId remove_input_param(Module& m, BehaviorId b, std::size_t pos) {
    Behavior* beh = m.behavior_mut(b);
    if (beh == nullptr || pos >= beh->input_params.size() || !beh->input_params[pos])
        return {};
    const ParamInId in = take_at(beh->input_params, pos);
    m.touch(b);
    return in;
}

ParamId remove_output_param(Module& m, BehaviorId b, std::size_t pos) {
    Behavior* beh = m.behavior_mut(b);
    if (beh == nullptr || pos >= beh->output_params.size() || !beh->output_params[pos])
        return {};
    const ParamId out = take_at(beh->output_params, pos);
    m.touch(b);
    return out;
}

ParamId remove_local_param(Module& m, BehaviorId b, std::size_t pos) {
    Behavior* beh = m.behavior_mut(b);
    if (beh == nullptr || pos >= beh->local_params.size() || !beh->local_params[pos])
        return {};
    const ParamId local = take_at(beh->local_params, pos);
    m.touch(b);
    return local;
}

ParamInId replace_input_param(Module& m, BehaviorId b, std::size_t pos, ParamInId in) {
    Behavior* beh = m.behavior_mut(b);
    if (beh == nullptr || m.param_in(in) == nullptr || pos >= beh->input_params.size() ||
        !beh->input_params[pos])
        return {};
    const ParamInId old = beh->input_params[pos];
    beh->input_params[pos] = in;
    m.touch(b);
    return old;
}

ParamId replace_output_param(Module& m, BehaviorId b, std::size_t pos, ParamId out) {
    Behavior* beh = m.behavior_mut(b);
    const Param* p = m.param(out);
    if (beh == nullptr || p == nullptr || p->cls != ParamClass::Out || pos >= beh->output_params.size() ||
        !beh->output_params[pos])
        return {};
    const ParamId old = beh->output_params[pos];
    beh->output_params[pos] = out;
    m.touch(b);
    return old;
}

bool export_input_param(Module& m, BehaviorId b, ParamInId in) {
    if (m.behavior(b) == nullptr || m.param_in(in) == nullptr)
        return false;
    m.behavior_mut(b)->input_params.push_back(in);
    m.touch(b);
    return true;
}

bool export_output_param(Module& m, BehaviorId b, ParamId out) {
    const Param* p = m.param(out);
    if (m.behavior(b) == nullptr || p == nullptr || p->cls != ParamClass::Out)
        return false;
    m.behavior_mut(b)->output_params.push_back(out);
    m.touch(b);
    return true;
}

bool export_local_param(Module& m, BehaviorId b, ParamId local) {
    const Param* p = m.param(local);
    if (m.behavior(b) == nullptr || p == nullptr || p->cls != ParamClass::Local)
        return false;
    m.behavior_mut(b)->local_params.push_back(local);
    m.touch(b);
    return true;
}

namespace {

template <typename T>
void insert_at(std::vector<T>& list, std::ptrdiff_t pos, T x) {
    if (pos >= 0 && static_cast<std::size_t>(pos) <= list.size())
        list.insert(list.begin() + pos, x);
}

}  // namespace

bool export_input_param_at(Module& m, BehaviorId b, std::ptrdiff_t pos, ParamInId in) {
    if (m.behavior(b) == nullptr || m.param_in(in) == nullptr)
        return false;
    insert_at(m.behavior_mut(b)->input_params, pos, in);
    m.touch(b);
    return true;
}

bool export_output_param_at(Module& m, BehaviorId b, std::ptrdiff_t pos, ParamId out) {
    const Param* p = m.param(out);
    if (m.behavior(b) == nullptr || p == nullptr || p->cls != ParamClass::Out)
        return false;
    insert_at(m.behavior_mut(b)->output_params, pos, out);
    m.touch(b);
    return true;
}

bool set_param_type(Module& m, ParamId id, Guid type) {
    Param* p = m.param_mut(id);
    if (p == nullptr)
        return false;
    p->type = type;
    touch_entry(m, id);
    return true;
}

// CKParameterIn::SetType. With UpdateSource the type (and the new name) also
// go to the parameter the input reads from, as long as it belongs to the
// enclosing graph: along the chain of shared inputs, and finally to a local
// parameter of the parent (type_walk).
TypeWalk type_walk(const Module& m, ParamInId in) {
    TypeWalk w;
    ParamInId current = in;
    for (std::size_t steps = 0; steps <= m.entry_count(); ++steps) {
        const ParamIn* p = m.param_in(current);
        if (p == nullptr)
            break;
        w.inputs.push_back(current);
        const Behavior* owner = m.behavior(m.as_behavior(p->owner));
        if (owner == nullptr)
            break;
        const BehaviorId parent = owner->parent;
        if (!p->is_shared()) {
            const ParamId source = m.as_param(p->source);
            const Param* src = m.param(source);
            if (src != nullptr && src->cls == ParamClass::Local && src->owner == Ref(parent))
                w.local = source;
            break;
        }
        current = m.as_param_in(p->source);
        const ParamIn* next = m.param_in(current);
        if (next == nullptr || next->owner != Ref(parent))
            break;
    }
    return w;
}

bool set_param_in_type(Module& m, ParamInId in, Guid type, bool update_source,
                       std::optional<std::string_view> new_name) {
    if (m.param_in(in) == nullptr)
        return false;
    Batch batch(m);
    const TypeWalk w = update_source ? type_walk(m, in) : TypeWalk{{in}, {}};
    for (const ParamInId id : w.inputs) {
        ParamIn& p = *m.param_in_mut(id);
        p.type = type;
        if (new_name) {
            p.name = *new_name;  // SetName(NewName, FALSE): not shared
            p.object_flags &= ~object_flags::NameShared;
        }
        touch_entry(m, id);
    }
    if (Param* src = m.param_mut(w.local)) {
        src->type = type;
        if (new_name) {
            src->name = *new_name;
            src->object_flags &= ~object_flags::NameShared;
        }
        touch_entry(m, w.local);
    }
    return true;
}

bool set_as_myself_parameter(Module& m, ParamId local, bool myself) {
    Param* p = m.param_mut(local);
    if (p == nullptr || p->cls != ParamClass::Local)
        return false;
    if (myself) {
        p->type = myself_type(m, p->owner);
        p->object_flags |= object_flags::ParamThis;
    } else {
        p->object_flags &= ~object_flags::ParamThis;
    }
    touch_entry(m, local);
    return true;
}

bool set_direct_source(Module& m, ParamInId in, ParamId source) {
    if (!m.set_source_raw(in, source))
        return false;
    touch_entry(m, in);
    return true;
}

bool may_share(const Module& m, ParamInId in, ParamInId other) {
    ParamInId current = other;
    for (int depth = 0; m.param_in(current) != nullptr;) {
        if (current == in)
            return false;
        const ParamIn& p = *m.param_in(current);
        if (!p.is_shared())
            break;
        current = m.as_param_in(p.source);
        if (++depth > 1024)
            return false;
    }
    return true;
}

bool share_source_with(Module& m, ParamInId in, ParamInId other) {
    if (m.param_in(in) == nullptr || (other && m.param_in(other) == nullptr) || !may_share(m, in, other))
        return false;
    m.share_source_raw(in, other);
    touch_entry(m, in);
    return true;
}

namespace {

// CKParameterOut::AddDestination with CheckType TRUE, minus the type check
// (the caller's): the refusals and the append, without a version.
bool add_destination_impl(Module& m, ParamId out, ParamId dest) {
    const Param* p = m.param(out);
    const Param* d = m.param(dest);
    if (p == nullptr || p->cls != ParamClass::Out || d == nullptr)
        return false;
    if ((d->object_flags & object_flags::ParamThis) != 0)
        return false;
    // Refuse when `out` is reachable from `dest` through output parameters'
    // destinations (breadth first, as CK walks it).
    if (d->cls == ParamClass::Out) {
        std::vector<ParamId> to_visit{dest};
        std::vector<ParamId> visited;
        for (std::size_t i = 0; i < to_visit.size(); ++i) {
            const ParamId cur = to_visit[i];
            if (!add_if_not_here(visited, cur))
                continue;
            if (cur == out)
                return false;
            const Param* c = m.param(cur);
            if (c == nullptr || c->cls != ParamClass::Out)
                continue;
            for (const ParamId next : c->destinations) {
                const Param* n = m.param(next);
                if (n == nullptr)
                    continue;
                if (next == out)
                    return false;
                if (n->cls == ParamClass::Out)
                    add_if_not_here(to_visit, next);
            }
        }
    }
    return add_if_not_here(m.param_mut(out)->destinations, dest);
}

}  // namespace

bool add_destination(Module& m, ParamId out, ParamId dest) {
    if (!add_destination_impl(m, out, dest))
        return false;
    touch_entry(m, out);
    return true;
}

bool remove_destination(Module& m, ParamId out, ParamId dest) {
    Param* p = m.param_mut(out);
    if (p == nullptr || p->cls != ParamClass::Out)
        return false;
    if (remove_first(p->destinations, dest))
        touch_entry(m, out);
    return true;
}

bool remove_all_destinations(Module& m, ParamId out) {
    Param* p = m.param_mut(out);
    if (p == nullptr || p->cls != ParamClass::Out)
        return false;
    if (!p->destinations.empty()) {
        p->destinations.clear();
        touch_entry(m, out);
    }
    return true;
}

bool set_param_owner(Module& m, ParamId id, Ref owner) {
    if (m.param(id) == nullptr || !valid_owner(m, owner))
        return false;
    Batch batch(m);
    touch_entry(m, id);
    if (m.param(id)->cls == ParamClass::Local)
        set_local_owner(m, id, owner);
    else
        m.param_mut(id)->owner = owner;
    touch_entry(m, id);
    return true;
}

bool set_param_in_owner(Module& m, ParamInId id, Ref owner) {
    const ParamIn* const p = m.param_in(id);
    if (p == nullptr || !valid_owner(m, owner))
        return false;
    if (p->owner == owner)
        return true;
    Batch batch(m);
    touch_entry(m, id);
    m.param_in_mut(id)->owner = owner;
    touch_entry(m, id);
    return true;
}

// --------------------------------------------------------------- operations

bool add_parameter_operation(Module& m, BehaviorId graph, OperationId op) {
    Behavior* g = m.behavior_mut(graph);
    if (!is_graph(g) || m.operation(op) == nullptr)
        return false;
    Batch batch(m);
    touch_entry(m, op);
    add_if_not_here(g->operations, op);
    m.operation_mut(op)->owner = graph;
    m.touch(graph);
    return true;
}

OperationId remove_parameter_operation(Module& m, BehaviorId graph, std::size_t pos) {
    Behavior* g = m.behavior_mut(graph);
    if (!is_graph(g) || pos >= g->operations.size() || m.operation(g->operations[pos]) == nullptr)
        return {};
    const OperationId op = take_at(g->operations, pos);
    m.operation_mut(op)->owner = {};
    m.touch(graph);
    return op;
}

OperationId remove_parameter_operation(Module& m, BehaviorId graph, OperationId op) {
    Behavior* g = m.behavior_mut(graph);
    if (!is_graph(g) || m.operation(op) == nullptr || !remove_first(g->operations, op))
        return {};
    m.operation_mut(op)->owner = {};
    m.touch(graph);
    return op;
}

bool reconstruct_operation(Module& m, OperationId id, Guid operation, Guid out_type, Guid in1_type,
                           Guid in2_type, NameView name) {
    if (m.operation(id) == nullptr)
        return false;
    Batch batch(m);
    const bool dynamic =
        (m.operation(id)->object_flags & object_flags::Dynamic) == object_flags::Dynamic;
    const auto mark = [dynamic](std::uint32_t& flags) {
        if (dynamic)
            flags |= object_flags::Dynamic;
    };
    m.operation_mut(id)->operation = operation;
    // Existing parameters are retyped; missing ones are created unnamed.
    if (m.param_in(m.operation(id)->in1) != nullptr) {
        set_param_in_type(m, m.operation(id)->in1, in1_type, false, std::nullopt);
    } else {
        const ParamInId in1 = m.new_param_in(in1_type, std::nullopt);
        mark(m.param_in_mut(in1)->object_flags);
        m.operation_mut(id)->in1 = in1;
    }
    if (m.param_in(m.operation(id)->in2) != nullptr) {
        set_param_in_type(m, m.operation(id)->in2, in2_type, false, std::nullopt);
    } else {
        const ParamInId in2 = m.new_param_in(in2_type, std::nullopt);
        mark(m.param_in_mut(in2)->object_flags);
        m.operation_mut(id)->in2 = in2;
    }
    if (m.param(m.operation(id)->out) != nullptr) {
        set_param_type(m, m.operation(id)->out, out_type);
    } else {
        const ParamId out = m.new_param(ParamClass::Out, out_type, std::nullopt);
        mark(m.param_mut(out)->object_flags);
        m.operation_mut(id)->out = out;
    }
    return update_operation(m, id, name);
}

// CKParameterOperation::Update: the operation's name, and its three
// parameters owned by it with the fixed names; the output flagged PARAMOP.
// The function lookup is not a program field (S6).
bool update_operation(Module& m, OperationId id, NameView name) {
    Operation* op = m.operation_mut(id);
    if (op == nullptr)
        return false;
    // Names are set with SetName(..., TRUE) (a NULL operation name, from an
    // unknown code, clears NAMESHARED); a parameter that already has its
    // fixed name is left alone.
    const auto name_shared = [](Name& field, std::uint32_t& flags, NameView value) {
        set_name(field, flags, value, true);
    };
    name_shared(op->name, op->object_flags, name);
    if (ParamIn* in1 = m.param_in_mut(op->in1)) {
        in1->owner = id;
        if (in1->name != "Pin 0")
            name_shared(in1->name, in1->object_flags, "Pin 0");
    }
    if (ParamIn* in2 = m.param_in_mut(op->in2)) {
        in2->owner = id;
        if (in2->name != "Pin 1")
            name_shared(in2->name, in2->object_flags, "Pin 1");
    }
    if (Param* out = m.param_mut(op->out)) {
        out->owner = id;
        out->object_flags |= object_flags::ParamOutParamOp;
        if (out->name != "Pout 0")
            name_shared(out->name, out->object_flags, "Pout 0");
    }
    m.touch(op->owner);
    return true;
}

bool set_operation_params(Module& m, OperationId id, ParamInId in1, ParamInId in2, ParamId out) {
    Operation* op = m.operation_mut(id);
    if (op == nullptr || (in1 && m.param_in(in1) == nullptr) || (in2 && m.param_in(in2) == nullptr) ||
        (out && m.param(out) == nullptr))
        return false;
    op->in1 = in1;
    op->in2 = in2;
    op->out = out;
    m.touch(op->owner);
    return true;
}

bool set_operation_owner(Module& m, OperationId id, BehaviorId owner) {
    Operation* op = m.operation_mut(id);
    if (op == nullptr || (owner && m.behavior(owner) == nullptr))
        return false;
    Batch batch(m);
    m.touch(op->owner);
    op->owner = owner;
    m.touch(owner);
    return true;
}

// ---------------------------------------------------------------- lifecycle

namespace {

std::uint32_t* object_id_field(Module& m, Ref ref) {
    switch (m.kind(ref).value_or(Kind::Prototype)) {
    case Kind::Behavior: return &m.behavior_mut(m.as_behavior(ref))->object_id;
    case Kind::Io: return &m.io_mut(m.as_io(ref))->object_id;
    case Kind::Link: return &m.link_mut(m.as_link(ref))->object_id;
    case Kind::ParamIn: return &m.param_in_mut(m.as_param_in(ref))->object_id;
    case Kind::Param: return &m.param_mut(m.as_param(ref))->object_id;
    case Kind::Operation: return &m.operation_mut(m.as_operation(ref))->object_id;
    case Kind::Prototype: break;
    }
    return nullptr;
}

}  // namespace

bool set_object_id(Module& m, Ref ref, std::uint32_t object_id) {
    std::uint32_t* field = object_id_field(m, ref);
    if (field == nullptr)
        return false;
    if (*field != object_id) {
        *field = object_id;
        touch_entry(m, ref);
    }
    return true;
}

bool attach_script(Module& m, std::uint32_t object, BehaviorId script) {
    const WorldObject* o = m.object(object);
    const Behavior* b = m.behavior(script);
    if (o == nullptr || b == nullptr)
        return false;
    if (const std::vector<BehaviorId>* list = m.scripts(object);
        list != nullptr && std::find(list->begin(), list->end(), script) != list->end())
        return false;
    if (!b->target && !m.classes().is_child_of(o->class_id, b->compatible_class))
        return false;
    Batch batch(m);
    m.touch(script);
    set_owner_impl(m, script, object, 0);
    m.scripts_mut(object).push_back(script);
    sort_scripts(m, object);
    return true;
}

BehaviorId detach_script(Module& m, std::uint32_t object, std::size_t pos) {
    const std::vector<BehaviorId>* list = m.scripts(object);
    if (list == nullptr || pos >= list->size() || m.behavior((*list)[pos]) == nullptr)
        return {};
    const BehaviorId script = (*list)[pos];
    Batch batch(m);
    m.touch(script);
    set_owner_impl(m, script, 0, 0);
    std::vector<BehaviorId>& scripts = m.scripts_mut(object);
    take_at(scripts, pos);
    if (scripts.empty())
        m.drop_scripts(object);
    return script;
}

BehaviorId detach_script(Module& m, std::uint32_t object, BehaviorId script) {
    const std::vector<BehaviorId>* list = m.scripts(object);
    if (list == nullptr || m.behavior(script) == nullptr)
        return {};
    const auto it = std::find(list->begin(), list->end(), script);
    if (it == list->end())
        return {};
    return detach_script(m, object, static_cast<std::size_t>(it - list->begin()));
}

bool detach_all_scripts(Module& m, std::uint32_t object) {
    Batch batch(m);
    while (m.scripts(object) != nullptr && !m.scripts(object)->empty()) {
        if (!detach_script(m, object, std::size_t{0}))
            return false;
    }
    return true;
}

namespace {

bool is_dynamic(const Module& m, Ref ref) {
    std::uint32_t flags = 0;
    switch (m.kind(ref).value_or(Kind::Prototype)) {
    case Kind::Behavior: flags = m.behavior(m.as_behavior(ref))->object_flags; break;
    case Kind::Io: flags = m.io(m.as_io(ref))->object_flags; break;
    case Kind::Link: flags = m.link(m.as_link(ref))->object_flags; break;
    case Kind::ParamIn: flags = m.param_in(m.as_param_in(ref))->object_flags; break;
    case Kind::Param: flags = m.param(m.as_param(ref))->object_flags; break;
    case Kind::Operation: flags = m.operation(m.as_operation(ref))->object_flags; break;
    case Kind::Prototype: break;
    }
    return (flags & object_flags::Dynamic) == object_flags::Dynamic;
}

// PrepareDependencies of each class (CKObject, CKBehavior,
// CKParameterOperation; the others add only themselves). An entry already in
// the set stops the walk; a static entry is left out when the top of CK's
// m_DynamicObjects stack is dynamic.
struct Closure {
    const Module& m;
    std::vector<Ref> out;
    std::vector<bool> seen;
    std::vector<Ref> stack;

    void prepare(Ref ref) {
        const std::optional<Kind> k = m.kind(ref);
        if (!k || *k == Kind::Prototype)
            return;
        if (!stack.empty() && is_dynamic(m, stack.back()) && !is_dynamic(m, ref))
            return;
        if (seen[ref.index])
            return;
        seen[ref.index] = true;
        out.push_back(ref);
        stack.push_back(ref);
        if (*k == Kind::Behavior) {
            const Behavior b = *m.behavior(m.as_behavior(ref));
            prepare(b.target);
            prepare_all(b.inputs);
            prepare_all(b.outputs);
            if (b.kind == BehaviorKind::Graph) {
                prepare_all(b.links);
                prepare_all(b.children);
                prepare_all(b.operations);
            }
            prepare_all(b.input_params);
            prepare_all(b.output_params);
            prepare_all(b.local_params);
        } else if (*k == Kind::Operation) {
            const Operation op = *m.operation(m.as_operation(ref));
            prepare(op.in1);
            prepare(op.in2);
            prepare(op.out);
        }
        // FinishPrepareDependencies pops the top, whatever it is. CKBehaviorIO
        // and CKBehaviorLink have no PrepareDependencies of their own, so they
        // never call it and stay on the stack (CKObject::PrepareDependencies).
        if (*k != Kind::Io && *k != Kind::Link && !stack.empty())
            stack.pop_back();
    }

    template <typename T>
    void prepare_all(const std::vector<T>& list) {
        for (const T& x : list)
            prepare(x);
    }
};

// The script at the top of a behaviour's parent chain, if it is a script
// (CKBehavior::GetOwnerScript).
BehaviorId owner_script(const Module& m, BehaviorId b) {
    const BehaviorId root = m.root_of(b);
    const Behavior* r = m.behavior(root);
    return r != nullptr && (r->flags & behavior_flags::Script) != 0 ? root : BehaviorId{};
}

// Unhooks one entry from the survivors (PreDelete of its class).
template <typename Going>
void pre_delete(Module& m, Ref ref, const Going& going) {
    switch (*m.kind(ref)) {
    case Kind::Behavior: {
        // CKBehavior::PreDelete: a script leaves its object's list, any other
        // behaviour its parent's children.
        const BehaviorId id = m.as_behavior(ref);
        const Behavior& b = *m.behavior(id);
        if ((b.flags & behavior_flags::Script) != 0) {
            if (m.object(b.owner_object) != nullptr && m.scripts(b.owner_object) != nullptr)
                remove_first(m.scripts_mut(b.owner_object), id);
        } else if (Behavior* parent = m.behavior_mut(b.parent); is_graph(parent) && !going(b.parent)) {
            remove_first(parent->children, id);
        }
        break;
    }
    case Kind::Io: {
        // CKBehaviorIO::PreDelete: out of the owner's list (chosen by the IN
        // bit), and every link of the owner's graph and of its parent's graph
        // that ends at it loses that end.
        const IoId id = m.as_io(ref);
        const Io& io = *m.io(id);
        Behavior* owner = m.behavior_mut(io.owner);
        if (owner == nullptr || going(io.owner))
            break;
        remove_first(io.is_input() ? owner->inputs : owner->outputs, id);
        const auto clear_ends = [&m, id](const Behavior* graph) {
            if (!is_graph(graph))
                return;
            for (const LinkId l : graph->links) {
                if (Link* link = m.link_mut(l)) {
                    if (link->start == id)
                        link->start = {};
                    if (link->end == id)
                        link->end = {};
                }
            }
        };
        clear_ends(owner);
        clear_ends(m.behavior(owner->parent));
        break;
    }
    case Kind::Link: {
        // CKBehaviorLink::PreDelete: out of the start IO's list and out of the
        // links of the start IO's owner, which need not be the graph that
        // holds the link.
        const LinkId id = m.as_link(ref);
        const Link& l = *m.link(id);
        Io* start = m.io_mut(l.start);
        if (start == nullptr)
            break;
        if (!going(l.start))
            remove_first(start->links, id);
        if (Behavior* owner = m.behavior_mut(start->owner); owner != nullptr && !going(start->owner)) {
            if (is_graph(owner))
                remove_first(owner->links, id);
        }
        break;
    }
    case Kind::ParamIn: {
        // CKParameterIn::PreDelete: an operation's input slot is cleared; a
        // behaviour input leaves the input list and the target of its owner
        // and of every graph above it.
        const ParamInId id = m.as_param_in(ref);
        const Ref owner = m.param_in(id)->owner;
        if (!m.kind(owner) || going(owner))
            break;
        if (Operation* op = m.operation_mut(m.as_operation(owner))) {
            if (op->in1 == id)
                op->in1 = {};
            if (op->in2 == id)
                op->in2 = {};
            break;
        }
        BehaviorId beh = m.as_behavior(owner);
        for (std::size_t steps = 0; steps < m.entry_count(); ++steps) {
            Behavior* b = m.behavior_mut(beh);
            if (b == nullptr)
                break;
            if (b->target == id)
                b->target = {};
            remove_first(b->input_params, id);
            beh = b->parent;
        }
        break;
    }
    case Kind::Param: {
        const ParamId id = m.as_param(ref);
        const Param& p = *m.param(id);
        if (p.cls == ParamClass::Local) {
            // CKParameterLocal::PreDelete.
            if (Behavior* b = m.behavior_mut(m.as_behavior(p.owner)); b != nullptr && !going(p.owner))
                remove_first(b->local_params, id);
            break;
        }
        // CKParameterOut::PreDelete: only inside a script that stays. Walks
        // up from the owner, leaving every behaviour's output list and
        // clearing an operation's output slot.
        BehaviorId beh = m.as_behavior(p.owner);
        if (const Operation* op = m.operation(m.as_operation(p.owner)))
            beh = op->owner;
        if (m.behavior(beh) == nullptr)
            break;
        const BehaviorId script = owner_script(m, beh);
        if (!script || going(script))
            break;
        Ref up = p.owner;
        for (std::size_t steps = 0; steps < m.entry_count(); ++steps) {
            if (Behavior* b = m.behavior_mut(m.as_behavior(up))) {
                if (!going(up))
                    remove_first(b->output_params, id);
                up = b->parent;
            } else if (Operation* op = m.operation_mut(m.as_operation(up))) {
                if (op->out == id)
                    op->out = {};
                up = op->owner;
            } else {
                break;
            }
        }
        break;
    }
    case Kind::Operation: {
        // CKParameterOperation::PreDelete.
        const OperationId id = m.as_operation(ref);
        const BehaviorId owner = m.operation(id)->owner;
        if (Behavior* b = m.behavior_mut(owner); is_graph(b) && !going(owner))
            remove_first(b->operations, id);
        break;
    }
    case Kind::Prototype:
        break;
    }
}

}  // namespace

std::vector<Ref> dependencies(const Module& m, std::span<const Ref> roots) {
    Closure c{m, {}, std::vector<bool>(m.entry_count(), false), {}};
    for (const Ref r : roots)
        c.prepare(r);
    return std::move(c.out);
}

void destroy(Module& m, std::span<const Ref> entries, bool notify) {
    std::vector<bool> marked(m.entry_count(), false);
    std::vector<Ref> live;
    for (const Ref r : entries) {
        const std::optional<Kind> k = m.kind(r);
        if (!k || *k == Kind::Prototype || marked[r.index])
            continue;
        marked[r.index] = true;
        live.push_back(r);
    }
    if (live.empty())
        return;
    const auto going = [&m, &marked](Ref r) { return m.kind(r).has_value() && marked[r.index]; };

    Batch batch(m);
    for (const Ref r : live)
        touch_entry(m, r);

    // CheckPreDeletion of every parameter (only with notification).
    if (notify) {
        for (std::uint32_t i = 0; i < m.entry_count(); ++i) {
            const Ref r = m.entry(i);
            if (!r || marked[i])
                continue;
            if (ParamIn* in = m.param_in_mut(m.as_param_in(r)); in != nullptr && going(in->source)) {
                in->source = {};  // the shared flag stays, as in CK
                touch_entry(m, r);
            } else if (Param* p = m.param_mut(m.as_param(r)); p != nullptr && p->cls == ParamClass::Out) {
                const auto before = p->destinations.size();
                std::erase_if(p->destinations, going);
                if (p->destinations.size() != before)
                    touch_entry(m, r);
            }
        }
    }

    for (const Ref r : live)
        pre_delete(m, r, going);
    for (const Ref r : live)
        m.free_entry(r);
}

std::vector<Ref> copy(Module& m, std::span<const CopyItem> items, std::span<const ObjectRemap> objects) {
    Batch batch(m);
    std::vector<std::pair<Ref, Ref>> map;  // source -> copy, in item order

    // CKObject::Copy keeps only these two bits of the source's object flags,
    // then copies the name with the source's NAMESHARED bit
    // (SetName(name, shared)); each class then copies its own mask.
    constexpr std::uint32_t Shown =
        object_flags::Visible | object_flags::HierarchicalHide | object_flags::NameShared;
    const auto shown = [](std::uint32_t fresh, std::uint32_t src) { return (fresh & ~Shown) | (src & Shown); };

    // Create every copy, in item order, from its source (Copy of each class).
    std::vector<Ref> copies;
    for (const CopyItem& item : items) {
        Ref dst;
        switch (m.kind(item.source).value_or(Kind::Prototype)) {
        case Kind::Behavior: {
            Behavior src = *m.behavior(m.as_behavior(item.source));
            const BehaviorId id = m.new_behavior(src.name);
            Behavior& b = *m.behavior_mut(id);
            src.object_flags = shown(b.object_flags, src.object_flags);
            src.structure_version = 0;
            b = std::move(src);
            dst = id;
            break;
        }
        case Kind::Io: {
            const Io src = *m.io(m.as_io(item.source));
            const IoId id = m.new_io(src.name);
            Io& io = *m.io_mut(id);
            io.object_flags = (shown(io.object_flags, src.object_flags) & ~object_flags::IoMask) |
                              (src.object_flags & object_flags::IoMask);
            io.owner = src.owner;
            dst = id;
            break;
        }
        case Kind::Link: {
            const Link src = *m.link(m.as_link(item.source));
            const LinkId id = m.new_link();
            Link& l = *m.link_mut(id);
            l.name = src.name;
            l.object_flags = shown(l.object_flags, src.object_flags);
            l.initial_delay = src.initial_delay;
            l.start = src.start;
            l.end = src.end;
            dst = id;
            break;
        }
        case Kind::ParamIn: {
            const ParamIn src = *m.param_in(m.as_param_in(item.source));
            const ParamInId id = m.new_param_in(src.type, src.name);
            ParamIn& p = *m.param_in_mut(id);
            p.object_flags = (shown(p.object_flags, src.object_flags) & ~object_flags::ParamMask) |
                             (src.object_flags & object_flags::ParamMask);
            p.owner = src.owner;
            p.source = src.source;
            dst = id;
            break;
        }
        case Kind::Param: {
            const Param src = *m.param(m.as_param(item.source));
            const ParamId id = m.new_param(src.cls, src.type, src.name);
            Param& p = *m.param_mut(id);
            p.object_flags = (shown(p.object_flags, src.object_flags) & ~object_flags::ParamMask) |
                             (src.object_flags & object_flags::ParamMask);
            p.owner = src.owner;
            dst = id;
            // CKParameterOut::Copy re-adds each destination with AddDestination,
            // which drops "myself" locals and repeats (its type check is not
            // modelled). The copy still carries the source's owner: no version.
            for (const ParamId d : src.destinations)
                add_destination_impl(m, id, d);
            break;
        }
        case Kind::Operation: {
            const Operation src = *m.operation(m.as_operation(item.source));
            const OperationId id = m.new_operation(src.name);
            Operation& op = *m.operation_mut(id);
            const std::uint32_t flags = shown(op.object_flags, src.object_flags);
            op = src;
            op.object_flags = flags;
            dst = id;
            break;
        }
        case Kind::Prototype:
            break;
        }
        if (dst) {
            *object_id_field(m, dst) = item.object_id;
            map.emplace_back(item.source, dst);
        }
        copies.push_back(dst);
    }

    // Lookups by entry number: the source each copy came from, and which
    // entries are copies.
    std::vector<Ref> source_at(m.entry_count());
    std::vector<Ref> copy_at(m.entry_count());
    std::vector<bool> is_copy(m.entry_count(), false);
    for (const auto& [from, to] : map) {
        source_at[from.index] = from;
        copy_at[from.index] = to;
        is_copy[to.index] = true;
    }
    const auto remap = [&source_at, &copy_at](Ref r) {
        if (r && r.index < source_at.size() && source_at[r.index] == r)
            return copy_at[r.index];
        return r;
    };
    const auto remap_as = [&remap]<Kind K>(Id<K> id) {
        const Ref r = remap(id);
        return Id<K>{r.index, r.generation};
    };
    const auto remap_list = [&remap_as](auto& list) {
        for (auto& x : list)
            x = remap_as(x);
    };

    // Remap every copy, in item order (RemapDependencies of each class).
    for (const auto& [from, to] : map) {
        switch (*m.kind(to)) {
        case Kind::Behavior: {
            const BehaviorId id = m.as_behavior(to);
            Behavior& b = *m.behavior_mut(id);
            for (const ObjectRemap& o : objects) {
                if (o.from == b.owner_object && b.owner_object != 0) {
                    b.owner_object = o.to;
                    break;
                }
            }
            b.parent = remap_as(b.parent);
            b.target = remap_as(b.target);
            remap_list(b.inputs);
            remap_list(b.outputs);
            remap_list(b.input_params);
            remap_list(b.output_params);
            remap_list(b.local_params);
            remap_list(b.children);
            remap_list(b.links);
            remap_list(b.operations);
            // Every local in the list, copied or not, is given to the copy; one
            // that is not a copy leaves its old root.
            const std::vector<ParamId> locals = b.local_params;
            for (const ParamId local : locals) {
                if (m.param(local) == nullptr)
                    continue;
                if (!is_copy[local.index])
                    touch_entry(m, local);
                set_local_owner(m, local, id);
            }
            m.touch(id);
            break;
        }
        case Kind::Io: {
            Io& io = *m.io_mut(m.as_io(to));
            io.owner = remap_as(io.owner);
            break;
        }
        case Kind::Link: {
            const LinkId id = m.as_link(to);
            Link& l = *m.link_mut(id);
            l.start = remap_as(l.start);
            l.end = remap_as(l.end);
            // The copy joins its start IO's list, in remap order; the start may
            // be an IO outside the copied set.
            if (Io* start = m.io_mut(l.start)) {
                add_if_not_here(start->links, id);
                m.touch(start->owner);
            }
            break;
        }
        case Kind::ParamIn: {
            ParamIn& p = *m.param_in_mut(m.as_param_in(to));
            p.owner = remap(p.owner);
            p.source = remap(p.source);
            break;
        }
        case Kind::Param: {
            Param& p = *m.param_mut(m.as_param(to));
            p.owner = remap(p.owner);
            remap_list(p.destinations);
            break;
        }
        case Kind::Operation: {
            const OperationId id = m.as_operation(to);
            Operation& op = *m.operation_mut(id);
            op.in1 = remap_as(op.in1);
            op.in2 = remap_as(op.in2);
            op.out = remap_as(op.out);
            op.owner = remap_as(op.owner);
            const Name name = op.name;
            update_operation(m, id, name);
            break;
        }
        case Kind::Prototype:
            break;
        }
        touch_entry(m, to);
    }
    return copies;
}

}  // namespace reck2::program
