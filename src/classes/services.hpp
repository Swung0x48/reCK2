#pragma once

// What the object services of the script classes share: loading, saving, copying, deleting and registering. The objects
// of a file or a copy name each other through CK_IDs; here those become the module's handles and back.
//
// The services write the module's entries themselves (Module::*_mut) and mark what was edited with touch, because an
// edit operation (program/edit.hpp) would also do what the other objects' own services are about to do.

#include <algorithm>
#include <vector>

#include "access.hpp"

namespace reck2::own {

// The entry of an object, if it is of this kind.
template <program::Kind K>
program::Id<K> entry_as(const Engine& e, CKObject* o) {
    const program::Ref entry = Access::entry(o);
    return e.scripts.module.kind(entry) == K ? program::Id<K>{entry.index, entry.generation} : program::Id<K>{};
}

template <program::Kind K>
void read(const Engine& e, CKContext* context, CKStateChunk& chunk, program::Id<K>& id) {
    id = entry_as<K>(e, chunk.ReadObject(context));
}

// A list without what is not there or of another class.
template <program::Kind K>
void read(const Engine& e, CKContext* context, CKStateChunk& chunk, std::vector<program::Id<K>>& list) {
    list.clear();
    const XObjectPointerArray& objects = chunk.ReadXObjectArray(context);
    for (CKObject** o = objects.Begin(); o != objects.End(); ++o)
        if (const program::Id<K> id = entry_as<K>(e, *o))
            list.push_back(id);
}

template <program::Kind K>
void write(const Engine& e, CKStateChunk& chunk, const std::vector<program::Id<K>>& list) {
    chunk.StartObjectIDSequence(static_cast<int>(list.size()));
    for (const program::Id<K> id : list)
        chunk.WriteObjectSequence(e.object(id));
}

// The entry that stands for another one after a copy: its copy, itself when it was not copied.
template <program::Kind K>
void remap(const Engine& e, CKDependenciesContext& context, program::Id<K>& id) {
    id = entry_as<K>(e, context.Remap(e.object(id)));
}

template <program::Kind K>
void remap(const Engine& e, CKDependenciesContext& context, std::vector<program::Id<K>>& list) {
    for (program::Id<K>& id : list)
        remap(e, context, id);
}

// An owner is a script object, or one of the world's.
inline void remap_owner(const Engine& e, CKDependenciesContext& context, program::Ref& owner, CKObject*& other) {
    CKObject* const next = context.Remap(owner ? e.object(owner) : other);
    owner = Access::entry(next);
    other = owner ? nullptr : next;
}

template <typename T>
bool erase(std::vector<T>& list, T x) {
    const auto it = std::find(list.begin(), list.end(), x);
    if (it == list.end())
        return false;
    list.erase(it);
    return true;
}

template <typename T>
bool lists(const std::vector<T>& list, program::Ref x) {
    return x && std::find(list.begin(), list.end(), x) != list.end();
}

// Whether the object of an entry is there and stays: what a deletion still has to put in order.
inline bool stays(const Engine& e, program::Ref entry) {
    CKObject* const o = e.object(entry);
    return o && !o->IsToBeDeleted();
}

}  // namespace reck2::own
