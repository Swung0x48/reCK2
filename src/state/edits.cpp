#include "reck2/state/edits.hpp"

#include <utility>
#include <vector>

#include "reck2/program/edit.hpp"
#include "reck2/program/flags.hpp"

namespace reck2::state {

using program::Guid;
using program::Module;
using program::ParamId;

namespace {

bool is_myself_local(const program::Param& p) {
    return p.cls == program::ParamClass::Local && (p.object_flags & program::object_flags::ParamThis) != 0;
}

// The state half of CKParameter::SetType from `from` to the type the
// program edit gave `p` (CKParameter.cpp).
void retype_value(const Module& m, Store& s, const value::TypeRegistry& types, ParamId p, Guid from) {
    const Guid to = m.param(p)->type;
    if (types.retype(from, to, m.classes()) == value::Retype::Reset)
        s.reset_value(p, types.initial_value(to).bytes);
}

// The state half of CKParameterLocal::SetAsMyselfParameter(TRUE), after the
// program edit gave the local its type: SetType (or SetGUID(CKPGUID_BEOBJECT))
// from `from`, then the CK_ID.
void myself_value(const Module& m, Store& s, const value::TypeRegistry& types, ParamId local, Guid from) {
    retype_value(m, s, types, local, from);
    s.write_myself(m, local);
}

}  // namespace

bool add_sub_behavior_link(Module& m, Store& s, program::BehaviorId graph, program::LinkId link) {
    if (!program::add_sub_behavior_link(m, graph, link))
        return false;
    s.clear_in_delayed_list(link);
    return true;
}

program::LinkId remove_sub_behavior_link(Module& m, Store& s, program::BehaviorId graph, std::size_t pos) {
    const program::LinkId link = program::remove_sub_behavior_link(m, graph, pos);
    if (link)
        s.remove_delayed(graph, link);
    return link;
}

program::LinkId remove_sub_behavior_link(Module& m, Store& s, program::BehaviorId graph, program::LinkId link) {
    const program::LinkId removed = program::remove_sub_behavior_link(m, graph, link);
    if (removed)
        s.remove_delayed(graph, removed);
    return removed;
}

bool set_param_type(Module& m, Store& s, const value::TypeRegistry& types, ParamId p, Guid type) {
    const program::Param* q = m.param(p);
    if (!q)
        return false;
    const value::Retype r = types.retype(q->type, type, m.classes());
    if (r == value::Retype::None)
        return true;
    program::set_param_type(m, p, type);
    if (r == value::Retype::Reset)
        s.reset_value(p, types.initial_value(type).bytes);
    return true;
}

bool set_param_in_type(Module& m, Store& s, const value::TypeRegistry& types, program::ParamInId in, Guid type,
                       bool update_source, std::optional<std::string_view> new_name) {
    program::Batch batch(m);  // one version increase however often the local is retyped
    const ParamId local = update_source ? program::type_walk(m, in).local : ParamId{};
    const program::Param* q = m.param(local);
    const Guid from = q ? q->type : Guid{};
    if (!program::set_param_in_type(m, in, type, update_source, new_name))
        return false;
    if (q) {
        // The program edit gave the local the type; CKParameter::SetType
        // decides whether it keeps it and what happens to the value.
        program::set_param_type(m, local, from);
        set_param_type(m, s, types, local, type);
    }
    return true;
}

bool set_as_myself_parameter(Module& m, Store& s, const value::TypeRegistry& types, ParamId local, bool myself) {
    const program::Param* q = m.param(local);
    if (!q)
        return false;
    const Guid from = q->type;
    if (!program::set_as_myself_parameter(m, local, myself))
        return false;
    if (myself)
        myself_value(m, s, types, local, from);
    return true;
}

bool set_param_owner(Module& m, Store& s, const value::TypeRegistry& types, ParamId p, program::Ref owner) {
    const program::Param* q = m.param(p);
    if (!q)
        return false;
    const Guid from = q->type;
    if (!program::set_param_owner(m, p, owner))
        return false;
    if (is_myself_local(*m.param(p)))
        myself_value(m, s, types, p, from);
    return true;
}

bool set_owner(Module& m, Store& s, const value::TypeRegistry& types, program::BehaviorId b, std::uint32_t object) {
    if (!m.behavior(b))
        return false;
    // The subtree CKBehavior::SetOwner can reach through SetSubBehaviorOwner,
    // with each behaviour's owner object and its "myself" locals' types now.
    struct Before {
        program::BehaviorId behavior;
        std::uint32_t owner = 0;
        std::vector<std::pair<ParamId, Guid>> locals;
    };
    std::vector<Before> before;
    std::vector<bool> seen(m.entry_count(), false);
    std::vector<program::BehaviorId> todo{b};
    seen[b.index] = true;
    while (!todo.empty()) {
        const program::BehaviorId id = todo.back();
        todo.pop_back();
        const program::Behavior& beh = *m.behavior(id);
        Before rec{id, beh.owner_object, {}};
        for (const ParamId local : beh.local_params)
            if (const program::Param* p = m.param(local); p && is_myself_local(*p))
                rec.locals.emplace_back(local, p->type);
        before.push_back(std::move(rec));
        if (beh.kind != program::BehaviorKind::Graph)
            continue;
        for (const program::BehaviorId child : beh.children) {
            if (m.behavior(child) && !seen[child.index]) {
                seen[child.index] = true;
                todo.push_back(child);
            }
        }
    }

    if (!program::set_owner(m, b, object))
        return false;
    for (const Before& rec : before) {
        if (m.behavior(rec.behavior)->owner_object == rec.owner)
            continue;  // CK only calls SetOwner on the locals when m_Owner changes
        for (const auto& [local, from] : rec.locals)
            myself_value(m, s, types, local, from);
    }
    return true;
}

}  // namespace reck2::state
