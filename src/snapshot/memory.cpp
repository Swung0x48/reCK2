#include "world.hpp"
#include "../classes/access.hpp"

namespace reck2::snapshot {

World::World(CKContext& context) : ck(context), scripts(context), memory(own::Access::engine(&context).world) {}

namespace {

void each_stored(World& world, const EachStored& f) {
    scene_flags(world, f);
    array_cells(world, f);
    object_states(world, f);
}

// A copy or a restore of the memory that goes by the marks if nobody else took them since the last one.
template<class F>
void by_marks(World& world, F f) {
    auto& engine = own::Access::engine(&world.ck);
    auto& last = world.memory;
    const bool known = !last.look_at_all && last.taken == engine.world_taken;
    last.look_at_all = true;   // until it is done: it can run out of memory
    f(last.copies, known);
    last.taken = ++engine.world_taken;
    last.look_at_all = false;
}

}  // namespace

void take_memory(World& world, state::Copy& into) {
    by_marks(world, [](state::Copies& copies, bool known) { copies.take(known); });
    into = world.memory.copies.last();
}

void put_memory(World& world, const state::Copy& from) {
    by_marks(world, [&](state::Copies& copies, bool known) { copies.put_back(from, known, [](const std::byte*) {}); });
}

std::string compare_memory(World& world, const Image& a, const Image& b) {
    if (a.memory.shares(b.memory)) return {};
    // What lies there is found by the scenes and arrays of today.
    Archive io(world.buffer);
    columns(world, io);
    for (auto c : {CKCID_SCENE, CKCID_DATAARRAY})
        if (!std::ranges::equal(world.ck.m_ObjectManager->m_ClassLists[c], a.objects.who->classes[c]->ids)) return "the scenes or arrays";
    if (!(*a.parts[0] == io.written())) return "the columns of the arrays";
    state::Copy now;
    take_memory(world, now);
    using Stored = std::vector<std::pair<std::string, std::string>>;
    const auto stored = [&](const state::Copy& copy) {
        put_memory(world, copy);
        Stored all;
        each_stored(world, [&](const std::string& whose, const void*, size_t, std::string_view value) { all.emplace_back(whose, value); });
        return all;
    };
    const Stored x = stored(a.memory), y = stored(b.memory);
    put_memory(world, now);
    const auto [p, q] = std::ranges::mismatch(x, y);
    return p != x.end() ? p->first : q != y.end() ? q->first : "";
}

std::string unmarked_memory(World& world) {
    if (world.memory.look_at_all || world.memory.taken != own::Access::engine(&world.ck).world_taken) return {};
    const auto* at = world.memory.copies.unmarked();
    if (!at) return {};
    std::string whose = "the world's memory where nobody has state";
    each_stored(world, [&](const std::string& words, const void* first, size_t n, std::string_view) {
        const std::less<> before;
        auto* begin = static_cast<const std::byte*>(first);
        if (!before(at, begin) && before(at, begin + n)) whose = words;
    });
    return whose;
}

}  // namespace reck2::snapshot
