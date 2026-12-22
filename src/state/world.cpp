#include "reck2/state/world.hpp"

#include <algorithm>

namespace reck2::state {

namespace {

template <class Row>
Row* find(std::map<std::uint32_t, Row>& rows, std::uint32_t id) {
    const auto it = rows.find(id);
    return it == rows.end() ? nullptr : &it->second;
}

template <class Row>
bool same_ids(const std::map<std::uint32_t, Row>& a, const std::map<std::uint32_t, Row>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                      [](const auto& x, const auto& y) { return x.first == y.first; });
}

// Every record of `rows` assigned from the one of the same CK_ID in `saved`
// (same_ids holds).
template <class Row>
void put_back(std::map<std::uint32_t, Row>& rows, const std::map<std::uint32_t, Row>& saved) {
    auto from = saved.begin();
    for (auto& [id, row] : rows)
        row = (from++)->second;
}

}  // namespace

// ArrayRow: the words of string cells follow the texts (world.hpp).
ArrayRow& ArrayRow::operator=(const ArrayRow& o) {
    column_types = o.column_types;
    cells = o.cells;
    texts = o.texts;
    key_column = o.key_column;
    order = o.order;
    column_index = o.column_index;
    point_texts();
    return *this;
}

// A row that is not well formed equals nothing, not even itself.
bool ArrayRow::operator==(const ArrayRow& o) const {
    if (!well_formed() || !o.well_formed() || column_types != o.column_types || texts != o.texts || key_column != o.key_column || order != o.order ||
        column_index != o.column_index || cells.size() != o.cells.size())
        return false;
    for (std::size_t r = 0; r < cells.size(); ++r)
        for (std::size_t c = 0; c < column_types.size(); ++c)
            if (column_types[c] != StringColumn && cells[r][c] != o.cells[r][c])
                return false;
    return true;
}

bool ArrayRow::well_formed() const {
    if (texts.size() != cells.size())
        return false;
    for (std::size_t r = 0; r < cells.size(); ++r) {
        if (cells[r].size() != column_types.size() || texts[r].size() != column_types.size())
            return false;
        for (std::size_t c = 0; c < column_types.size(); ++c)
            if (texts[r][c] && column_types[c] != StringColumn)
                return false;
    }
    return true;
}

void ArrayRow::set_text(std::size_t row, std::size_t column, std::optional<std::string_view> text) {
    if (text)
        texts[row][column] = std::string(*text);
    else
        texts[row][column].reset();
    point_text(row, column);
}

// A row that is not well formed (one being built) is copied as it is.
void ArrayRow::point_texts() {
    if (!well_formed())
        return;
    for (std::size_t r = 0; r < cells.size(); ++r)
        for (std::size_t c = 0; c < column_types.size(); ++c)
            if (column_types[c] == StringColumn)
                point_text(r, c);
}

void ArrayRow::point_text(std::size_t row, std::size_t column) {
    const std::optional<std::string>& t = texts[row][column];
    cells[row][column] = t ? reinterpret_cast<std::uintptr_t>(t->data()) : 0;
}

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
    return find(entities_, id);
}

bool World::set_entity(std::uint32_t id, const EntityRow& row) {
    return set(entities_, id, row);
}

const MeshRow* World::mesh(std::uint32_t id) const {
    const auto it = meshes_.find(id);
    return it == meshes_.end() ? nullptr : &it->second;
}

bool World::set_mesh(std::uint32_t id, const MeshRow& row) {
    return set(meshes_, id, row);
}

GroupRow* World::group(std::uint32_t id) {
    return find(groups_, id);
}

bool World::set_group(std::uint32_t id, const GroupRow& row) {
    return set(groups_, id, row);
}

ArrayRow* World::array(std::uint32_t id) {
    return find(arrays_, id);
}

bool World::set_array(std::uint32_t id, const ArrayRow& row) {
    return row.well_formed() && set(arrays_, id, row);
}

// A family record from outside, in place over an earlier one; only for an
// object that exists.
template <class Row>
bool World::set(std::map<std::uint32_t, Row>& rows, std::uint32_t id, const Row& row) {
    const ObjectRow* o = object(id);
    if (!o || !o->exists)
        return false;
    rows[id] = row;
    return true;
}

std::optional<std::uint8_t> World::key(std::uint32_t code) const {
    const auto it = keys_.find(code);
    return it == keys_.end() ? std::nullopt : std::optional<std::uint8_t>(it->second);
}

bool World::restore(const World& saved) {
    const bool same_rows =
        std::equal(objects_.begin(), objects_.end(), saved.objects_.begin(), saved.objects_.end(),
                   [](const auto& a, const auto& b) {
                       return a.first == b.first && a.second.class_id == b.second.class_id &&
                              a.second.name == b.second.name;
                   });
    if (!same_rows || !same_ids(entities_, saved.entities_) || !same_ids(groups_, saved.groups_) ||
        !same_ids(arrays_, saved.arrays_))
        return false;
    auto from = saved.objects_.begin();
    for (auto& [id, row] : objects_) {
        row.exists = from->second.exists;
        row.object_flags = from->second.object_flags;
        row.scripts = from->second.scripts;
        ++from;
    }
    // In place: the matrices, the boxes and the cells of an array of the
    // same shape keep their addresses.
    put_back(entities_, saved.entities_);
    put_back(groups_, saved.groups_);
    put_back(arrays_, saved.arrays_);
    meshes_ = saved.meshes_;
    keys_ = saved.keys_;
    tt_time_ = saved.tt_time_;
    return true;
}

}  // namespace reck2::state
