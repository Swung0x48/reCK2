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

bool World::restore(const World& saved) {
    const bool same_rows =
        std::equal(objects_.begin(), objects_.end(), saved.objects_.begin(), saved.objects_.end(),
                   [](const auto& a, const auto& b) {
                       return a.first == b.first && a.second.class_id == b.second.class_id &&
                              a.second.name == b.second.name;
                   });
    if (!same_rows)
        return false;
    auto from = saved.objects_.begin();
    for (auto& [id, row] : objects_) {
        row.exists = from->second.exists;
        row.object_flags = from->second.object_flags;
        row.scripts = from->second.scripts;
        ++from;
    }
    return true;
}

}  // namespace reck2::state
