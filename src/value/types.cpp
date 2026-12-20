#include "reck2/value/types.hpp"

#include <algorithm>
#include <utility>
#include <vector>

namespace reck2::value {

using program::Guid;

bool TypeRegistry::add_type(TypeDesc desc) {
    if (types_.count(key(desc.guid)))
        return false;
    // The registered types have no cycle, so this walk ends.
    for (std::optional<Guid> g = desc.derived_from; g && (g->d1 || g->d2); g = parent(*g))
        if (*g == desc.guid)
            return false;
    const GuidKey k = key(desc.guid);
    types_.emplace(k, std::move(desc));
    order_.push_back(k);
    return true;
}

const TypeDesc* TypeRegistry::type(Guid guid) const {
    const auto it = types_.find(key(guid));
    return it == types_.end() ? nullptr : &it->second;
}

std::int32_t TypeRegistry::index_of(Guid guid) const {
    const auto it = std::find(order_.begin(), order_.end(), key(guid));
    return it == order_.end() ? -1 : static_cast<std::int32_t>(it - order_.begin());
}

const TypeDesc* TypeRegistry::type_at(std::int32_t index) const {
    if (index < 0 || index >= count())
        return nullptr;
    return &types_.at(order_[static_cast<std::size_t>(index)]);
}

// CKParameterManager::GetParameterGuidParentGuid: the DerivedFrom of a
// registered type, when it is not zero (CKGUID::IsValid; CKPGUID_NONE counts).
std::optional<Guid> TypeRegistry::parent(Guid type) const {
    const TypeDesc* t = this->type(type);
    if (!t || (!t->derived_from.d1 && !t->derived_from.d2))
        return std::nullopt;
    return t->derived_from;
}

// CKParameterManager::IsDerivedFrom and IsDerivedFromIntern: equal type
// indices (two unregistered GUIDs are both -1), else the child must be
// registered and the parent registered and on its DerivedFrom chain; the walk
// stops at a zero DerivedFrom, at CKPGUID_NONE and at an unregistered type.
bool TypeRegistry::is_derived_from(Guid child, Guid parent) const {
    const TypeDesc* c = type(child);
    const TypeDesc* p = type(parent);
    if (child == parent || (!c && !p))
        return true;
    if (!p)
        return false;
    while (c) {
        if (c->derived_from == parent)
            return true;
        if ((!c->derived_from.d1 && !c->derived_from.d2) || c->derived_from == GuidNone)
            return false;
        c = type(c->derived_from);
    }
    return false;
}

// CKParameterManager::IsTypeCompatible.
bool TypeRegistry::is_compatible(Guid a, Guid b) const {
    const bool ra = type(a) != nullptr;
    const bool rb = type(b) != nullptr;
    if (a == b || (!ra && !rb))
        return true;
    if (!ra || !rb)
        return false;
    return is_derived_from(a, b) || is_derived_from(b, a);
}

Guid TypeRegistry::reported(Guid type) const {
    return this->type(type) ? type : Guid{};
}

state::InitialValue TypeRegistry::initial_value(Guid type) const {
    const TypeDesc* t = this->type(type);
    if (!t)
        return {};
    return {std::vector<std::uint8_t>(t->default_size, 0)};
}

Retype TypeRegistry::retype(Guid from, Guid to, const program::ClassHierarchy& classes) const {
    const TypeDesc* next = type(to);
    const TypeDesc* old = type(from);
    if (!next || old == next)
        return Retype::None;
    if (old && (is_derived_from(from, to) || is_derived_from(to, from)) &&
        (old->class_id == 0 || classes.is_child_of(old->class_id, next->class_id)))
        return Retype::Keep;
    return Retype::Reset;
}

std::uint32_t TypeRegistry::add_operation(Guid operation, Guid res, Guid p1, Guid p2, OperationFn fn) {
    const std::uint32_t number = add_function(std::move(fn));
    operations_[{key(operation), key(p1), key(p2), key(res)}] = number;
    return number;
}

std::uint32_t TypeRegistry::add_function(OperationFn fn) {
    functions_.push_back(std::move(fn));
    return static_cast<std::uint32_t>(functions_.size());
}

const OperationFn* TypeRegistry::operation_function(std::uint32_t number) const {
    if (number == 0 || number > functions_.size() || !functions_[number - 1])
        return nullptr;
    return &functions_[number - 1];
}

// CKParameterManager::GetOperationFunction, step by step: the exact entry
// (tree order p1, p2, result), then the parents in CK's seven combinations, in
// CK's order, each a full recursive lookup. An entry whose function is empty
// counts as none (CK's cell with a NULL Operation).
std::uint32_t TypeRegistry::find_operation(Guid operation, Guid res, Guid p1, Guid p2) const {
    // CK returns at once for an operation that was never registered
    // (OperationGuidToCode < 0); this also spares the fallback walk.
    const auto first = operations_.lower_bound({key(operation), 0, 0, 0});
    if (first == operations_.end() || std::get<0>(first->first) != key(operation))
        return 0;
    const auto it = operations_.find({key(operation), key(p1), key(p2), key(res)});
    if (it != operations_.end() && operation_function(it->second))
        return it->second;

    const std::optional<Guid> pr = parent(res);
    const std::optional<Guid> pp1 = parent(p1);
    const std::optional<Guid> pp2 = parent(p2);
    std::uint32_t f = 0;
    if (pp1 && pp2 && pr && (f = find_operation(operation, *pr, *pp1, *pp2)))
        return f;
    if (pp1 && pp2 && (f = find_operation(operation, res, *pp1, *pp2)))
        return f;
    if (pp1 && pr && (f = find_operation(operation, *pr, *pp1, p2)))
        return f;
    if (pp1 && (f = find_operation(operation, res, *pp1, p2)))
        return f;
    if (pp2 && pr && (f = find_operation(operation, *pr, p1, *pp2)))
        return f;
    if (pp2 && (f = find_operation(operation, res, p1, *pp2)))
        return f;
    if (pr)
        return find_operation(operation, *pr, p1, p2);
    return 0;
}

}  // namespace reck2::value
