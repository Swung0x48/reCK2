#include "reck2/state/world.hpp"

#include <algorithm>

namespace reck2::state {

const ObjectRow* World::object(std::uint32_t id) const {
    const auto it = objects_.find(id);
    return it == objects_.end() ? nullptr : &it->second;
}

bool World::set_object(std::uint32_t id, const ObjectRow& row) {
    if (id == 0 || (row.exists && row.class_id == 0))
        return false;
    const auto it = objects_.find(id);
    if (!row.exists) {
        if (it == objects_.end())
            objects_.emplace(id, ObjectRow{});
        else
            it->second.exists = false;
        return true;
    }
    if (it == objects_.end()) {
        objects_.emplace(id, row);
        return true;
    }
    ObjectRow& have = it->second;
    if (have.class_id == 0) {
        have = row;  // the first class and name of a row known absent until now
        return true;
    }
    if (have.class_id != row.class_id || have.name != row.name)
        return false;
    // The name is not written again: a handle's m_Name may point at it.
    have.exists = true;
    have.object_flags = row.object_flags;
    have.scripts = row.scripts;
    return true;
}

bool World::set_object_flags(std::uint32_t id, std::uint32_t flags) {
    const auto it = objects_.find(id);
    if (it == objects_.end() || !it->second.exists)
        return false;
    it->second.object_flags = flags;
    return true;
}

EntityRow* World::entity(std::uint32_t id) {
    const auto it = entities_.find(id);
    return it == entities_.end() ? nullptr : &it->second;
}

bool World::set_entity(std::uint32_t id, const EntityRow& row) {
    const ObjectRow* o = object(id);
    if (!o || !o->exists)
        return false;
    entities_[id] = row;
    return true;
}

bool World::restore(const World& saved) {
    const bool same_rows =
        std::equal(objects_.begin(), objects_.end(), saved.objects_.begin(), saved.objects_.end(),
                   [](const auto& a, const auto& b) {
                       return a.first == b.first && a.second.class_id == b.second.class_id &&
                              a.second.name == b.second.name;
                   });
    const bool same_entities =
        std::equal(entities_.begin(), entities_.end(), saved.entities_.begin(), saved.entities_.end(),
                   [](const auto& a, const auto& b) { return a.first == b.first; });
    if (!same_rows || !same_entities)
        return false;
    auto from = saved.objects_.begin();
    for (auto& [id, row] : objects_) {
        row.exists = from->second.exists;
        row.object_flags = from->second.object_flags;
        row.scripts = from->second.scripts;
        ++from;
    }
    auto entity = saved.entities_.begin();
    for (auto& [id, row] : entities_)
        row = (entity++)->second;  // in place: the matrices keep their addresses
    return true;
}

}  // namespace reck2::state
