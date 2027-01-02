#include "world.hpp"

namespace reck2::snapshot {

namespace {

// These records must match before the first write. Content follows them.
constexpr Part guards[] = {
    {"array columns", columns, columns_key}, {"attributes", attributes, attributes_key},
    {"current scene or attached scripts", scene_layout, scene_layout_key},
    {"message types", message_layout, message_layout_key},
    {"indirect parameters", indirect, indirect_key}, {"dependency options", dependencies},
    {"scene graph nodes", render_layout, render_layout_key}, {"render bindings", render_bindings},
    {"mesh layout", mesh_layout, mesh_layout_key}
};

constexpr Part content[] = {
    {"time", time}, {"parameters in arrays", cell_parameters, cell_parameters_key}, {"groups", groups, groups_key},
    {"scene settings", scene_settings}, {"scenes", scenes, scenes_key},
    {"heap values", heap}, {"messages", messages}, {"wave sounds", waves},
    {"motion", motion}, {"scene graph", scene_graph}, {"2D entities", screens, screens_key}, {"cameras", cameras},
    {"lights", lights}, {"materials", materials}, {"textures", textures},
    {"render callbacks", render_callbacks}
};

std::string difference(const char* name, const SharedBytes& a, const SharedBytes& b) {
    if (&a == &b || a == b) return {};
    const auto x = a.flat(), y = b.flat();
    auto first = std::ranges::mismatch(x, y).in1 - x.begin();
    return std::string(name) + " at byte " + std::to_string(first);
}

// The part as it is now, and its bytes are those of the last one if they are the same.
const std::shared_ptr<const SharedBytes>& take(World& world, const Part& part, size_t number) {
    auto& last = world.parts[number];
    const auto key = part.key ? part.key(world) : World::Key{};
    if (last && key != World::Key{} && key == world.keys[number]) return last;
    Archive io(world.buffer);
    part.transfer(world, io);
    if (!last || !(*last == io.written())) last = std::make_shared<SharedBytes>(io.written(), last ? *last : SharedBytes());
    world.keys[number] = key;
    return last;
}

}  // namespace

CKQWORD Image::size() const {
    CKQWORD bytes = scripts.bytes() + CKQWORD(scripts.frame.next_frame.Size()) * (sizeof(CK_ID) + sizeof(int));
    auto& who = *objects.who;
    bytes += sizeof(who.last) + who.free.size() + who.dynamic.size();
    bytes += objects.flags.size();
    for (auto* records : {&entities, &meshes})
        for (size_t i = 0; i < records->size(); ++i) bytes += (*records)[i].size();
    bytes += who.recipes->bytes;
    for (auto& part : parts) bytes += part->size();
    for (auto& section : managers) bytes += section.bytes.size();
    bytes += memory.bytes();
    return bytes;
}

void look_at_all(World& world) {
    world.scripts.look_at_all();
    world.entities.look_at_all = world.meshes.look_at_all = true;
    world.who.reset();
    world.flags.look_at_all = true;
    world.memory.look_at_all = true;
    std::ranges::fill(world.keys, World::Key{});
    world.versions.clear();
}

std::string unannounced(World& world) {
    if (auto why = unannounced_objects(world); !why.empty()) return why;
    for (size_t i = 0; i < world.parts.size(); ++i) {
        auto& part = i < std::size(guards) ? guards[i] : content[i - std::size(guards)];
        if (!part.key || world.keys[i] == World::Key{} || part.key(world) != world.keys[i]) continue;
        Archive io(world.buffer);
        part.transfer(world, io);
        if (!(*world.parts[i] == io.written())) return std::string(part.name) + " changed, and no counter says so";
    }
    return {};
}

void capture(World& world, Image& into) {
    world.scripts.take(into.scripts);
    take_objects(world, into.objects);
    for (auto& handle : into.scripts.frame.objects)
        if (auto it = world.restored.find(handle.Id);
            it != world.restored.end() && it->second.native == handle.Lifetime)
            handle.Lifetime = it->second.original;
    take_entities(world, into.entities);
    take_meshes(world, into.meshes);
    take_memory(world, into.memory);
    // Snapshots share the bytes of a part that is as it was in the last one.
    world.parts.resize(std::size(guards) + std::size(content));
    world.keys.resize(world.parts.size());
    size_t number = 0;
    for (auto list : {std::span<const Part>(guards), std::span<const Part>(content)}) {
        for (auto& part : list) take(world, part, number++);
    }
    into.parts = world.parts;
}

std::string check(World& world, const Image& from, Changes& changes) {
    if (auto issue = check_objects(world, from.objects, changes); !issue.empty()) return issue;
    if (auto why = world.scripts.check_values(from.scripts, changes.create)) return *why;
    for (const auto& handle : from.scripts.frame.objects)
        if (!world.ck.GetObjectByHandle(handle) && !from.objects.who->recipes->find(handle.Id))
            return "active object " + std::to_string(handle.Id) + " was replaced";
    size_t i = 0;
    for (auto& part : guards) {
        auto& now = take(world, part, i);
        auto& then = from.parts[i++];
        if (now != then && !(*now == *then)) return std::string(part.name) + " changed";
    }
    return read_support(world, from.managers, false);
}

void restore(World& world, const Image& from, const Changes& changes) {
    put_objects(world, from.objects, changes);
    auto frame = from.scripts.frame;
    for (auto& handle : frame.objects) handle = world.ck.GetObjectHandle(handle.Id);
    auto scripts = [&] {
        if (auto why = world.scripts.put_back(from.scripts, frame)) throw std::runtime_error(*why);
    };
    scripts();
    bool joined = false;   // members can have joined a scene
    auto transfer = [&](const Part& part) {
        if (part.transfer == scene_graph) put_entities(world, from.entities);
        const size_t number = std::size(guards) + (&part - content);
        if (part.key && world.parts[number] == from.parts[number] && world.keys[number] == part.key(world)) return;
        Archive io(*from.parts[number]);
        part.transfer(world, io);
        io.finish();
        joined |= part.transfer == scenes;
        if (!part.key) return;
        world.parts[number] = from.parts[number];
        world.keys[number] = part.key(world);
    };
    auto memory = [&] {
        put_memory(world, from.memory);
        find_places(world, changes.create, joined);
        auto& part = *std::ranges::find_if(content, [](auto& p) { return p.transfer == cell_parameters; });
        const size_t number = std::size(guards) + (&part - content);
        world.keys[number] = {};
        if (!world.restored.empty()) return transfer(part);
        world.parts[number] = from.parts[number];
        world.keys[number] = part.key(world);
    };
    for (const auto& part : content)
        if (part.transfer != render_callbacks && part.transfer != cell_parameters) transfer(part);
    put_meshes(world, from.meshes);
    memory();
    put_flags(world, from.objects);

    bool own_only;
    if (auto why = read_support(world, from.managers, true, &own_only); !why.empty()) throw std::runtime_error(why);
    // Rebuilding external controllers can set a pose, activate a port or
    // consume random numbers. Finish with the unmodified CK records.
    if (!own_only) {
        scripts();
        for (const auto& part : content)
            if (part.transfer == scene_graph || part.transfer == time || part.transfer == scenes) transfer(part);
        memory();
        put_flags(world, from.objects);
    }
    transfer(content[std::size(content) - 1]);
    for (auto& section : from.managers)
        if (section.support) section.support->Loaded();
    world.parts = from.parts;
    have_support(world, from.managers);
}

std::string compare(World& world, const Image& a, const Image& b, bool lives, bool exact) {
    if (auto why = world.scripts.compare(a.scripts, b.scripts, lives)) return *why;
    if (auto why = compare_objects(a.objects, b.objects, lives); !why.empty()) return why;
    if (auto why = compare_records(a, b, &Image::entities, CKCID_3DENTITY); !why.empty()) return why;
    if (auto why = compare_records(a, b, &Image::meshes, CKCID_MESH); !why.empty()) return why;
    size_t i = 0;
    for (auto list : {std::span<const Part>(guards), std::span<const Part>(content)}) {
        for (auto& part : list) {
            if (auto why = difference(part.name, *a.parts[i], *b.parts[i]); !why.empty()) return why;
            ++i;
        }
    }
    if (auto why = compare_memory(world, a, b); !why.empty()) return why;
    for (size_t k = 0; k < a.managers.size(); ++k) {
        auto& section = a.managers[k];
        if (!exact && same_support(world, section, b.managers[k])) continue;
        if (auto why = difference(section.name(), section.bytes, b.managers[k].bytes); !why.empty())
            return why;
    }
    return {};
}

}  // namespace reck2::snapshot
