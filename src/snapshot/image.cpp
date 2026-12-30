#include "world.hpp"

namespace reck2::snapshot {

namespace {

// These records must match before the first write. Content follows them.
constexpr Part guards[] = {
    {"array columns", columns}, {"attributes", attributes},
    {"scene membership or initial conditions", scene_layout}, {"message types", message_layout},
    {"indirect parameters or dependency options", dependencies},
    {"render bindings", render_layout}, {"mesh layout", mesh_layout}
};

constexpr Part content[] = {
    {"time", time}, {"arrays", arrays}, {"groups", groups}, {"scenes", scenes},
    {"heap values", heap}, {"recipients and messages", messages}, {"wave sounds", waves},
    {"motion", motion}, {"3D entities", entities}, {"2D entities", screens}, {"cameras", cameras},
    {"lights", lights}, {"materials", materials}, {"textures", textures}, {"meshes", meshes}
};

std::string difference(const char* name, const Bytes& a, const Bytes& b) {
    if (a == b) return {};
    auto first = std::ranges::mismatch(a, b).in1 - a.begin();
    return std::string(name) + " at byte " + std::to_string(first);
}

}  // namespace

CKQWORD Image::size() const {
    CKQWORD bytes = scripts.bytes() + CKQWORD(scripts.frame.next_frame.Size()) * (sizeof(CK_ID) + sizeof(int));
    bytes += sizeof(objects.last) + (objects.free.size() + objects.dynamic.size()) * sizeof(CK_ID);
    bytes += objects.flags.size() * sizeof(CKDWORD);
    for (auto& [key, recipe] : objects.recipes)
        bytes += sizeof(key) + sizeof(recipe.array) + sizeof(recipe.type) + recipe.name.size();
    for (auto& part : parts) bytes += part.size();
    for (auto& section : managers) bytes += section.bytes.size();
    return bytes;
}

void capture(World& world, Image& into) {
    world.scripts.take(into.scripts);
    take_objects(world, into.objects);
    into.parts.reserve(std::size(guards) + std::size(content));
    for (auto list : {std::span<const Part>(guards), std::span<const Part>(content)}) {
        for (auto& part : list) {
            Archive io(into.parts.emplace_back());
            part.transfer(world, io);
        }
    }
}

std::string check(World& world, const Image& from, Changes& changes) {
    if (auto issue = check_objects(world, from.objects, changes); !issue.empty()) return issue;
    if (auto why = world.scripts.check_values(from.scripts, changes.create)) return *why;
    if (!own::fits(*world.ck.GetBehaviorManager(), from.scripts.frame)) return "an active object was replaced";
    size_t i = 0;
    for (auto& part : guards) {
        Bytes current;
        Archive io(current);
        part.transfer(world, io);
        if (current != from.parts[i++]) return std::string(part.name) + " changed";
    }
    return read_support(from.managers, false);
}

void restore(World& world, const Image& from, const Changes& changes) {
    put_objects(world, from.objects, changes);
    if (auto why = world.scripts.put_back(from.scripts)) throw std::runtime_error(*why);
    size_t i = std::size(guards);
    for (auto& part : content) {
        Archive io(from.parts[i++]);
        part.transfer(world, io);
        io.finish();
    }
    if (auto why = read_support(from.managers, true); !why.empty()) throw std::runtime_error(why);
    for (auto& section : from.managers)
        if (section.support) section.support->Loaded();
}

std::string compare(World& world, const Image& a, const Image& b) {
    if (auto why = world.scripts.compare(a.scripts, b.scripts)) return *why;
    if (auto why = compare_objects(a.objects, b.objects); !why.empty()) return why;
    size_t i = 0;
    for (auto list : {std::span<const Part>(guards), std::span<const Part>(content)}) {
        for (auto& part : list) {
            if (auto why = difference(part.name, a.parts[i], b.parts[i]); !why.empty()) return why;
            ++i;
        }
    }
    for (size_t k = 0; k < a.managers.size(); ++k) {
        auto& section = a.managers[k];
        auto name = section.owner->GetName();
        if (auto why = difference(name ? name : "manager", section.bytes, b.managers[k].bytes); !why.empty())
            return why;
    }
    return {};
}

}  // namespace reck2::snapshot
