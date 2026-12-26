#include "stencil_code.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <new>
#include <string_view>
#include <utility>

namespace reck2::blocks {

namespace {

using lean::Operations;
using What = StencilHole::What;

template <typename F>
const void* function(F* one) {
    return reinterpret_cast<const void*>(one);
}

#if defined(_WIN32) && defined(_M_IX86)
extern "C" void _aulldiv();  // the compiler's own division of 64-bit numbers; only its address is wanted
#endif

const void* imported(std::string_view name) {
    static const std::map<std::string_view, const void*> known = {
#if defined(_WIN32) && defined(_M_IX86)
        // What the engine's own code calls here is not the C library's function of that name, and need not round alike.
        {"sin", function<double(double)>([](double x) { return std::sin(x); })},
        {"cos", function<double(double)>([](double x) { return std::cos(x); })},
        {"sqrt", function<double(double)>([](double x) { return std::sqrt(x); })},
        {"pow", function<double(double, double)>([](double x, double y) { return std::pow(x, y); })},
        {"_aulldiv", reinterpret_cast<const void*>(&_aulldiv)},
#endif
        {"memcpy", reinterpret_cast<const void*>(&std::memcpy)},
        {"memmove", reinterpret_cast<const void*>(&std::memmove)},
        {"memset", reinterpret_cast<const void*>(&std::memset)},
        {"abort", reinterpret_cast<const void*>(&std::abort)},
        {"sin", function<double(double)>(&std::sin)},
        {"cos", function<double(double)>(&std::cos)},
        {"sqrtf", function<float(float)>(&::sqrtf)},
        {"powf", function<float(float, float)>(&::powf)},
        {"vsnprintf", reinterpret_cast<const void*>(&std::vsnprintf)},
        {"strlen", reinterpret_cast<const void*>(&std::strlen)},
        {"strcmp", reinterpret_cast<const void*>(&std::strcmp)},
        {"strncmp", reinterpret_cast<const void*>(&std::strncmp)},
#if defined(_MSC_VER)
        {"__stdio_common_vsprintf", reinterpret_cast<const void*>(&::__stdio_common_vsprintf)},
#endif
        {"new", reinterpret_cast<const void*>(static_cast<void* (*)(std::size_t)>(&::operator new))},
        {"delete", reinterpret_cast<const void*>(static_cast<void (*)(void*)>(&::operator delete))},
    };
    const auto at = known.find(name);
    return at == known.end() ? nullptr : at->second;
}

void fill(std::byte* at, StencilHole::How how, std::int64_t value) {
    if (how == StencilHole::How::Absolute64) {
        std::memcpy(at, &value, sizeof value);
        return;
    }
    const auto word = static_cast<std::int32_t>(how == StencilHole::How::Relative32 ? value - reinterpret_cast<std::intptr_t>(at) : value);
    std::memcpy(at, &word, sizeof word);
}

std::uint64_t bit(std::int32_t n, StencilHole::How how) {
    return std::uint64_t{1} << (how == StencilHole::How::Absolute64 ? n : n % 32);
}

std::int64_t address(const std::byte* at) {
    return static_cast<std::int64_t>(reinterpret_cast<std::intptr_t>(at));
}

std::size_t aligned(std::size_t at, std::size_t to) {
    return (at + to - 1) & ~(to - 1);
}

constexpr std::uint8_t Jump = 0xe9;  // with a 32-bit distance from behind it
constexpr std::size_t JumpBytes = 5;

// What lies on the stack in a piece of code of that size at `place`.
void add_ranges(std::vector<StackRange>& to, std::span<const StackChange> changes, std::size_t place, std::size_t size) {
    for (std::size_t i = 0; i < changes.size(); ++i)
        if (changes[i].depth != 0) {
            const std::size_t end = i + 1 < changes.size() ? changes[i + 1].at : size;
            to.push_back({static_cast<std::uint32_t>(place + changes[i].at), static_cast<std::uint32_t>(place + end), changes[i].depth});
        }
}

}  // namespace

std::string StencilCode::open(const void* engine) {
    if (lean::stencil_digits({}) != all_.fixed)
        return "its stencils are older than its steps";
    const auto fixed = static_cast<std::uint32_t>(lean::fixed_stencils().size());
    for (std::uint32_t i = 0; engine && i < all_.forms.size(); ++i)
        if (const std::optional<lean::SiteForm> form = lean::read_form(all_.forms[i]))
            forms_.emplace(form->words(), fixed + i);

    std::vector<StackRange> ranges;
    add_ranges(ranges, all_.support_stack, 0, all_.executable);
    const std::size_t table_at = aligned(all_.support.size(), 8);
    const std::vector<std::byte> table = frame_table(ranges, std::nullopt, all_.executable, table_at);
    support_ = memory_.take(table_at + table.size());
    if (!support_)
        return "there is no memory for code below 2 GB";
    std::memcpy(support_, all_.support.data(), all_.support.size());
    std::ranges::copy(table, support_ + table_at);
    for (const StencilImport& i : all_.imports) {
        const void* const to = imported(i.name);
        if (!to)
            return std::format("its stencils need {}", i.name);
        std::memcpy(support_ + i.at, &to, sizeof to);
    }
    for (const StencilHole& hole : all_.support_holes)
        fill(support_ + hole.at, hole.how, address(support_) + hole.add);
    if (!finish(support_, all_.executable, table_at))
        return "the system lets no program make code";
    if (engine)
        reinterpret_cast<void (*)(const void*)>(support_ + all_.start)(engine);
    return {};
}

std::optional<std::uint32_t> StencilCode::large() const {
    const std::size_t others = lean::fixed_stencils().size() + all_.forms.size();
    return all_.rows.size() > others ? std::optional(static_cast<std::uint32_t>(others)) : std::nullopt;
}

std::optional<std::uint32_t> StencilCode::find(std::span<const std::uint32_t> words) const {
    const auto at = forms_.find(std::vector(words.begin(), words.end()));
    return at == forms_.end() ? std::nullopt : std::optional(at->second);
}

// From here on the code is run and no longer written, and the system knows its frames.
bool StencilCode::finish(std::byte* code, std::size_t bytes, std::size_t table) {
    return CodeMemory::seal(code, bytes) && frames_.emplace_back(code, table).known();
}

lean::native::Function StencilCode::stitch(const Operations& script, std::size_t& bytes) {
    // Where everything goes: the operations one after the other, what they hardly ever run, the way in, the graphs' lists,
    // and what the system is told of the stack.
    struct Place {
        std::size_t first, cold;
    };
    std::vector<Place> places;
    places.reserve(script.list.size());
    std::size_t at = 0;
    bool wide = false;
    std::vector<StackRange> ranges;
    const auto stack = [&](const StencilPart& part, std::size_t place) {
        add_ranges(ranges, all_.stack.subspan(part.stack, part.changes), place, part.size);
    };
    const auto falls = [&](std::size_t i) { return script.list[i].next == i + 1; };
    for (std::size_t i = 0; i < script.list.size(); ++i) {
        const StencilRow& s = all_.rows[script.list[i].stencil];
        places.push_back({at, 0});
        stack(s.first, at);
        at += s.first.size + (s.first.goes_on && !falls(i) ? JumpBytes : 0);
        wide |= s.wide;
    }
    for (std::size_t i = 0; i < script.list.size(); ++i)
        if (const StencilPart& cold = all_.rows[script.list[i].stencil].cold; cold.size != 0) {
            places[i].cold = at;
            stack(cold, at);
            at += cold.size + (cold.goes_on ? JumpBytes : 0);
        }
    const std::size_t entrance = aligned(at, 16);
    at = aligned(entrance + EntranceBytes, 64);
    std::vector<std::pair<std::size_t, std::size_t>> lists;  // of each graph: its children, its priorities
    for (const Operations::Graph& g : script.graphs) {
        const std::size_t children = at;
        at += g.children.size() * sizeof(void*);
        lists.emplace_back(children, at);
        at = aligned(at + g.priorities.size() * sizeof(std::int32_t), sizeof(void*));
    }
    const std::size_t table_at = aligned(at, 8);
    const std::vector<std::byte> table = frame_table(ranges, Entrance{static_cast<std::uint32_t>(entrance), wide}, at, table_at);
    at = table_at + table.size();
    bytes = at;
    std::byte* const to = memory_.take(at);
    if (!to)
        return nullptr;

    const auto begin = [&](std::uint32_t operation) { return address(to + places[operation].first); };
    const auto copy = [&](const Operations::Operation& o, const Place& place, const StencilPart& part, std::size_t where, bool jumps) {
        std::byte* const out = to + where;
        std::memcpy(out, all_.code.data() + part.at, part.size);
        if (jumps) {
            out[part.size] = static_cast<std::byte>(Jump);
            fill(out + part.size + 1, StencilHole::How::Relative32, begin(o.next) - 4);
        }
        const Operations::Graph& g = script.graphs[o.graph];
        for (const StencilHole& hole : all_.holes.subspan(part.holes, part.count)) {
            std::int64_t value = 0;
            switch (hole.what) {
            case What::Value: value = script.values[o.values + hole.n]; break;
            case What::Bit: value = static_cast<std::int64_t>(bit(script.values[o.values + hole.n], hole.how)); break;
            case What::BitLow: value = static_cast<std::uint32_t>(std::uint64_t{1} << script.values[o.values + hole.n]); break;
            case What::BitHigh: value = static_cast<std::int64_t>((std::uint64_t{1} << script.values[o.values + hole.n]) >> 32); break;
            case What::Next: value = begin(o.next); break;
            case What::Other: value = begin(o.other); break;
            case What::Graph: value = g.at; break;
            case What::Queue: value = g.queue; break;
            case What::Procedure: value = o.graph; break;
            case What::Children: value = address(to + lists[o.graph].first); break;
            case What::Priorities: value = address(to + lists[o.graph].second); break;
            case What::Support: value = address(support_); break;
            case What::Own: value = address(to + place.first); break;
            case What::OwnCold: value = address(to + place.cold); break;
            }
            fill(out + hole.at, hole.how, value + hole.add);
        }
    };
    for (std::size_t i = 0; i < script.list.size(); ++i) {
        const Operations::Operation& o = script.list[i];
        const StencilRow& s = all_.rows[o.stencil];
        copy(o, places[i], s.first, places[i].first, s.first.goes_on && !falls(i));
        if (s.cold.size != 0)
            copy(o, places[i], s.cold, places[i].cold, s.cold.goes_on);
    }
    write_entrance(to + entrance, to + places[script.graphs[0].begin].first, wide);
    for (std::size_t g = 0; g < lists.size(); ++g) {
        const Operations::Graph& graph = script.graphs[g];
        for (std::size_t n = 0; n < graph.children.size(); ++n) {
            const auto child = static_cast<std::intptr_t>(begin(graph.children[n]));
            std::memcpy(to + lists[g].first + n * sizeof child, &child, sizeof child);
        }
        if (!graph.priorities.empty())
            std::memcpy(to + lists[g].second, graph.priorities.data(), graph.priorities.size() * sizeof(std::int32_t));
    }
    std::ranges::copy(table, to + table_at);
    return finish(to, at, table_at) ? reinterpret_cast<lean::native::Function>(reinterpret_cast<std::uintptr_t>(to + entrance)) : nullptr;
}

}  // namespace reck2::blocks
