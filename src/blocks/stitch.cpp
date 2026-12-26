#include "reck2/blocks/stitch.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <initializer_list>
#include <map>
#include <new>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

#include "code_memory.hpp"
#include "reck2/blocks/engine_table.hpp"
#include "reck2/codec/binary.hpp"
#include "reck2/lean/stencils.hpp"
#include "stencil_set.hpp"

namespace reck2::blocks {

namespace {

using lean::Operations;
using What = StencilHole::What;

template <typename F>
const void* function(F* one) {
    return reinterpret_cast<const void*>(one);
}

const void* imported(std::string_view name) {
    static const std::map<std::string_view, const void*> known = {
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

std::int64_t address(const std::byte* at) {
    return static_cast<std::int64_t>(reinterpret_cast<std::intptr_t>(at));
}

std::size_t aligned(std::size_t at, std::size_t to) {
    return (at + to - 1) & ~(to - 1);
}

constexpr std::uint8_t Jump = 0xe9;  // with a 32-bit distance from behind it
constexpr std::size_t JumpBytes = 5;

// The way in from an ordinary call of a native::Function: a stencil keeps no register, so this does, and hands over the
// frame and the script's block where preserve_none has its first two arguments.
class Entrance {
public:
    static constexpr std::size_t Bytes = 256;

    static void write(std::byte* const at, const std::byte* begin, bool wide) {
        Entrance e{at};
#if defined(_WIN32)
        const std::initializer_list<int> take = {0x49, 0x89, 0xcc, 0x4c, 0x8b, 0x29};  // mov r12, rcx; mov r13, [rcx]
#else
        const std::initializer_list<int> take = {0x49, 0x89, 0xfc, 0x4c, 0x8b, 0x2f};  // the same with rdi
        wide = false;                                                                  // nobody there keeps xmm registers
#endif
        const int room = wide ? 0xc8 : 0x28;
        e.put({0x53, 0x55, 0x57, 0x56, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57});  // push rbx, rbp, rdi, rsi, r12 to r15
        e.put({0x48, 0x81, 0xec, room, 0, 0, 0});                                         // sub rsp, room
        if (wide)
            e.vectors(0x29);
        e.put(take);
        e.put({0xe8});  // call begin
        fill(e.at_, StencilHole::How::Relative32, address(begin) - 4);
        e.at_ += 4;
        if (wide)
            e.vectors(0x28);
        e.put({0x48, 0x81, 0xc4, room, 0, 0, 0});  // add rsp, room; pop them; ret
        e.put({0x41, 0x5f, 0x41, 0x5e, 0x41, 0x5d, 0x41, 0x5c, 0x5e, 0x5f, 0x5d, 0x5b, 0xc3});
    }

private:
    explicit Entrance(std::byte* at) : at_(at) {}
    void put(std::initializer_list<int> bytes) {
        for (const int b : bytes)
            *at_++ = static_cast<std::byte>(b);
    }
    // movaps between xmm6 to xmm15 and [rsp + 32 ...]; 0x29 stores, 0x28 loads.
    void vectors(int which) {
        for (int x = 6; x < 16; ++x) {
            if (x > 7)
                put({0x44});
            put({0x0f, which, 0x84 | (x & 7) << 3, 0x24, (0x20 + (x - 6) * 16) & 255, 0, 0, 0});
        }
    }
    std::byte* at_;
};

}  // namespace

// The stencils in this engine's memory.
struct Stitcher::Set final : lean::FormSet {
    const StencilSet& all;
    CodeMemory memory;
    std::byte* support = nullptr;
    std::map<std::vector<std::uint32_t>, std::uint32_t> forms;  // by words: the stencil

    explicit Set(const StencilSet& set) : all(set) {}

    std::optional<std::uint32_t> find(std::span<const std::uint32_t> words) const override {
        const auto at = forms.find(std::vector(words.begin(), words.end()));
        return at == forms.end() ? std::nullopt : std::optional(at->second);
    }

    std::string open();
    const std::byte* stitch(const Operations& script, std::size_t& bytes);
};

// What is wrong, else empty.
std::string Stitcher::Set::open() {
    if (std::string_view(all.engine) != engine_name())
        return "its stencils are those of another engine";
    if (lean::stencil_digits({}) != all.fixed)
        return "its stencils are older than its steps";
    const auto fixed = static_cast<std::uint32_t>(lean::fixed_stencils().size());
    for (std::uint32_t i = 0; i < all.forms.size(); ++i)
        if (const std::optional<lean::SiteForm> form = lean::read_form(all.forms[i]))
            forms.emplace(form->words(), fixed + i);

    support = memory.take(all.support.size());
    if (!support)
        return "there is no memory for code below 2 GB";
    std::memcpy(support, all.support.data(), all.support.size());
    for (const StencilImport& i : all.imports) {
        const void* const to = imported(i.name);
        if (!to)
            return std::format("its stencils need {}", i.name);
        std::memcpy(support + i.at, &to, sizeof to);
    }
    for (const StencilHole& hole : all.support_holes)
        fill(support + hole.at, hole.how, address(support) + hole.add);
    if (!CodeMemory::seal(support, all.executable))
        return "the system lets no program make code";
    const EngineTable table = engine_table();
    reinterpret_cast<void (*)(const void*)>(support + all.start)(&table);
    return {};
}

const std::byte* Stitcher::Set::stitch(const Operations& script, std::size_t& bytes) {
    // Where everything goes: the operations one after the other, what they hardly ever run, the way in, the graphs' lists.
    struct Place {
        std::size_t first, cold;
    };
    std::vector<Place> places;
    places.reserve(script.list.size());
    std::size_t at = 0;
    bool wide = false;
    const auto falls = [&](std::size_t i) { return script.list[i].next == i + 1; };
    for (std::size_t i = 0; i < script.list.size(); ++i) {
        const StencilRow& s = all.rows[script.list[i].stencil];
        places.push_back({at, 0});
        at += s.first.size + (s.first.goes_on && !falls(i) ? JumpBytes : 0);
        wide |= s.wide;
    }
    for (std::size_t i = 0; i < script.list.size(); ++i)
        if (const StencilPart& cold = all.rows[script.list[i].stencil].cold; cold.size != 0) {
            places[i].cold = at;
            at += cold.size + (cold.goes_on ? JumpBytes : 0);
        }
    const std::size_t entrance = aligned(at, 16);
    at = aligned(entrance + Entrance::Bytes, 64);
    std::vector<std::pair<std::size_t, std::size_t>> lists;  // of each graph: its children, its priorities
    for (const Operations::Graph& g : script.graphs) {
        const std::size_t children = at;
        at += g.children.size() * sizeof(void*);
        lists.emplace_back(children, at);
        at = aligned(at + g.priorities.size() * sizeof(std::int32_t), sizeof(void*));
    }
    bytes = at;
    std::byte* const to = memory.take(at);
    if (!to)
        return nullptr;

    const auto begin = [&](std::uint32_t operation) { return address(to + places[operation].first); };
    const auto copy = [&](const Operations::Operation& o, const Place& place, const StencilPart& part, std::size_t where, bool jumps) {
        std::byte* const out = to + where;
        std::memcpy(out, all.code.data() + part.at, part.size);
        if (jumps) {
            out[part.size] = static_cast<std::byte>(Jump);
            fill(out + part.size + 1, StencilHole::How::Relative32, begin(o.next) - 4);
        }
        const Operations::Graph& g = script.graphs[o.graph];
        for (const StencilHole& hole : all.holes.subspan(part.holes, part.count)) {
            std::int64_t value = 0;
            switch (hole.what) {
            case What::Value: value = script.values[o.values + hole.n]; break;
            case What::Bit: value = static_cast<std::int64_t>(std::uint64_t{1} << script.values[o.values + hole.n]); break;
            case What::Next: value = begin(o.next); break;
            case What::Other: value = begin(o.other); break;
            case What::Graph: value = g.at; break;
            case What::Queue: value = g.queue; break;
            case What::Procedure: value = o.graph; break;
            case What::Children: value = address(to + lists[o.graph].first); break;
            case What::Priorities: value = address(to + lists[o.graph].second); break;
            case What::Support: value = address(support); break;
            case What::Own: value = address(to + place.first); break;
            case What::OwnCold: value = address(to + place.cold); break;
            }
            fill(out + hole.at, hole.how, value + hole.add);
        }
    };
    for (std::size_t i = 0; i < script.list.size(); ++i) {
        const Operations::Operation& o = script.list[i];
        const StencilRow& s = all.rows[o.stencil];
        copy(o, places[i], s.first, places[i].first, s.first.goes_on && !falls(i));
        if (s.cold.size != 0)
            copy(o, places[i], s.cold, places[i].cold, s.cold.goes_on);
    }
    Entrance::write(to + entrance, to + places[script.graphs[0].begin].first, wide);
    for (std::size_t g = 0; g < lists.size(); ++g) {
        const Operations::Graph& graph = script.graphs[g];
        for (std::size_t n = 0; n < graph.children.size(); ++n) {
            const std::int64_t child = begin(graph.children[n]);
            std::memcpy(to + lists[g].first + n * sizeof child, &child, sizeof child);
        }
        if (!graph.priorities.empty())
            std::memcpy(to + lists[g].second, graph.priorities.data(), graph.priorities.size() * sizeof(std::int32_t));
    }
    return CodeMemory::seal(to, at) ? to + entrance : nullptr;
}

Stitcher::Stitcher(bool counted) : counted_(counted) {
    const StencilSet* const all = stencil_set();
    if (!all) {
        why_not_ = "there are no stencils for this system";
        return;
    }
    set_ = std::make_unique<Set>(*all);
    why_not_ = set_->open();
}
Stitcher::~Stitcher() = default;

const Stitcher::Made* Stitcher::make(const lean::Compiled& script, Sites& sites, const std::vector<std::uint32_t>& key) {
    if (!why_not_.empty())
        return nullptr;
    const auto take_out = [&sites](const std::vector<std::uint32_t>& blocks) {
        for (const std::uint32_t block : blocks)
            sites.placement.sites.erase(block);
    };
    if (const auto at = std::ranges::find(made_, key, [](const auto& m) -> const auto& { return m->key; }); at != made_.end()) {
        take_out((*at)->by_call);
        return at->get();
    }
    const auto start = std::chrono::steady_clock::now();
    auto made = std::make_unique<Made>();
    made->key = key;
    made->by_call = without_stencil(script, sites.placement, *set_);
    take_out(made->by_call);
    const Operations operations = operations_of(script, sites.placement, *set_, counted_);
    const std::byte* const entrance = set_->stitch(operations, made->bytes);
    if (!entrance)
        return nullptr;
    made->operations = operations.list.size();
    made->code = {made->key, reinterpret_cast<lean::native::Function>(reinterpret_cast<std::uintptr_t>(entrance)), nullptr};
    made->microseconds = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
    return made_.emplace_back(std::move(made)).get();
}

}  // namespace reck2::blocks
