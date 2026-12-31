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
#if defined(__APPLE__) && defined(__aarch64__)
        {"__sincos_stret", reinterpret_cast<const void*>(&__sincos_stret)},  // sin and cos of one number
#elif defined(_GNU_SOURCE)
        {"sincos", reinterpret_cast<const void*>(&::sincos)},
#endif
        {"new", reinterpret_cast<const void*>(static_cast<void* (*)(std::size_t)>(&::operator new))},
        {"delete", reinterpret_cast<const void*>(static_cast<void (*)(void*)>(&::operator delete))},
    };
    const auto at = known.find(name);
    return at == known.end() ? nullptr : at->second;
}

#if defined(__aarch64__)
// False: the place is too far for the instruction.
bool fill_instruction(std::byte* at, StencilHole::How how, std::int64_t value) {
    using How = StencilHole::How;
    std::uint32_t word = 0;
    std::memcpy(&word, at, sizeof word);
    const auto here = static_cast<std::int64_t>(reinterpret_cast<std::intptr_t>(at));
    const auto fits = [](std::int64_t distance, int bits) { return distance >> (bits - 1) == 0 || distance >> (bits - 1) == -1; };
    const auto put = [&word](std::int64_t what, int bits, int from) {
        word |= (static_cast<std::uint32_t>(what) & ((1u << bits) - 1)) << from;
    };
    bool good = true;
    switch (how) {
    case How::Branch26:
    case How::Branch19: {
        const int bits = how == How::Branch26 ? 26 : 19;
        const std::int64_t distance = (value - here) >> 2;
        good = (value - here) % 4 == 0 && fits(distance, bits);
        put(distance, bits, how == How::Branch26 ? 0 : 5);
        break;
    }
    case How::Page21: {
        const std::int64_t pages = (value >> 12) - (here >> 12);
        good = fits(pages, 21);
        put(pages, 2, 29);
        put(pages >> 2, 19, 5);
        break;
    }
    case How::Low12: {  // of a load or store it counts in what that moves
        const bool moves = (word & 0x3b000000) == 0x39000000;
        const std::uint32_t scale = !moves ? 0 : (word & 0x04800000) == 0x04800000 ? 4 : word >> 30;
        good = (value & ((1 << scale) - 1)) == 0;
        put((value & 0xfff) >> scale, 12, 10);
        break;
    }
    default: {  // First16: movz, Second16: movk; none is left for it: nop
        const auto number = static_cast<std::uint64_t>(value);
        const auto half = [number](int n) { return static_cast<std::uint32_t>(number >> (16 * n)) & 0xffff; };
        int n = 0;
        while (n < 3 && half(n) == 0)
            ++n;
        const std::uint32_t to = word & 31;
        if (how == How::First16) {
            n = number == 0 ? 0 : n;
            word = 0xd2800000 | static_cast<std::uint32_t>(n) << 21 | half(n) << 5 | to;
            break;
        }
        for (++n; n < 4 && half(n) == 0;)
            ++n;
        word = n >= 4 ? 0xd503201f : 0xf2800000 | static_cast<std::uint32_t>(n) << 21 | half(n) << 5 | to;
        break;
    }
    }
    std::memcpy(at, &word, sizeof word);
    return good;
}
#endif

bool fill(std::byte* at, StencilHole::How how, std::int64_t value) {
#if defined(__aarch64__)
    if (how > StencilHole::How::Absolute64)
        return reinterpret_cast<std::uintptr_t>(at) % 4 == 0 && fill_instruction(at, how, value);
#endif
    if (how == StencilHole::How::Absolute64) {
        std::memcpy(at, &value, sizeof value);
        return true;
    }
    if (how == StencilHole::How::Relative32) {
        value -= reinterpret_cast<std::intptr_t>(at);
        if (value < INT32_MIN || value > INT32_MAX)
            return false;
    }
    const auto word = static_cast<std::int32_t>(value);
    std::memcpy(at, &word, sizeof word);
    return true;
}

std::uint64_t bit(std::int32_t n, StencilHole::How how) {
    return std::uint64_t{1} << (how == StencilHole::How::Absolute32 ? n % 32 : n);
}

std::int64_t address(const std::byte* at) {
    return static_cast<std::int64_t>(reinterpret_cast<std::intptr_t>(at));
}

std::size_t aligned(std::size_t at, std::size_t to) {
    return (at + to - 1) & ~(to - 1);
}

#if defined(__aarch64__)
constexpr std::size_t JumpBytes = 4;
bool jump(std::byte* at, std::int64_t to) {
    constexpr std::uint32_t Jump = 0x14000000;
    std::memcpy(at, &Jump, sizeof Jump);
    return fill(at, StencilHole::How::Branch26, to);
}
#else
constexpr std::size_t JumpBytes = 5;
bool jump(std::byte* at, std::int64_t to) {
    *at = std::byte{0xe9};  // with a 32-bit distance from behind it
    return fill(at + 1, StencilHole::How::Relative32, to - 4);
}
#endif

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
    if ((indexed_ ? lean::indexed_digits({}) : lean::stencil_digits({})) != all_.fixed)
        return "its stencils are older than its steps";
    const auto fixed = indexed_ ? static_cast<std::uint32_t>(lean::IndexedStep::Count)
                                : static_cast<std::uint32_t>(lean::fixed_stencils().size());
    if (fixed + all_.forms.size() > all_.rows.size())
        return "its stencil table is incomplete";
    if (const std::size_t others = fixed + all_.forms.size(); all_.rows.size() > others)
        large_ = static_cast<std::uint32_t>(others);
    for (std::uint32_t i = 0; engine && i < all_.forms.size(); ++i)
        if (const std::optional<lean::SiteForm> form = lean::read_form(all_.forms[i]))
            forms_.emplace(form->words(), fixed + i);

    for (const StencilImport& i : all_.imports)
        if (!imported(i.name))
            return std::format("its stencils need {}", i.name);

    if (all_.start >= all_.executable || all_.executable > all_.support.size() || all_.support.size() > memory_->remaining())
        return "the stencil support does not fit";
    std::vector<StackRange> ranges;
    add_ranges(ranges, all_.support_stack, 0, all_.executable);
    const std::size_t table_at = aligned(all_.support.size(), 8);
    const std::vector<std::byte> table = frame_table(ranges, std::nullopt, all_.executable, table_at);
    if (table_at > memory_->remaining() || table.size() > memory_->remaining() - table_at)
        return "there is no memory for unwind information";
    support_bytes_ = table_at + table.size();
    support_ = memory_->take(support_bytes_);
    if (!support_)
        return "there is no memory for code";
    if (!CodeMemory::data(support_ + all_.executable, support_bytes_ - all_.executable)) {
        CodeMemory::seal(support_, all_.executable);
        return "there is no memory for stencil data";
    }
    std::memcpy(support_, all_.support.data(), all_.support.size());
    std::ranges::copy(table, support_ + table_at);
    for (const StencilImport& i : all_.imports) {
        const void* const to = imported(i.name);
        std::memcpy(support_ + i.at, &to, sizeof to);
    }
    bool reached = true;
    for (const StencilHole& hole : all_.support_holes)
        reached &= fill(support_ + hole.at, hole.how, address(support_) + hole.add);
    if (!finish(support_, all_.executable, table_at, reached))
        return reached ? "the system refused code or its unwind table" : "its stencils do not fit into the memory";
    if (engine)
        reinterpret_cast<void (*)(const void*)>(support_ + all_.start)(engine);
    return {};
}

std::optional<std::uint32_t> StencilCode::find(std::span<const std::uint32_t> words) const {
    const auto at = forms_.find(std::vector(words.begin(), words.end()));
    return at == forms_.end() ? std::nullopt : std::optional(at->second);
}

// From here on the code is run and no longer written, and the system knows its frames.
bool StencilCode::finish(std::byte* code, std::size_t bytes, std::size_t table, bool reached) {
    // Even on a failed patch the thread must leave write mode on Apple silicon.
    if (!CodeMemory::seal(code, bytes) || !reached)
        return false;
    if (frames_.emplace_back(code, table).known())
        return true;
    frames_.pop_back();
    return false;
}

void StencilCode::clear() {
    while (frames_.size() > 1)  // the first are the support's
        frames_.pop_back();
    memory_->discard(support_ + support_bytes_);
}

lean::native::Function StencilCode::stitch(const Operations& script, std::size_t& bytes) {
    // Lay out a section at a time. Conditional branches to cold code stay local, even
    // when a graph spans many megabytes. Entries in another section go through its table.
    constexpr auto Section = lean::native::regions::RegionSize;
    const auto room = memory_->remaining();
    if (script.graphs.empty() || script.list.empty() || script.list.size() > room)
        return nullptr;
    struct Place {
        std::size_t first, cold;
        bool jump;
    };
    std::vector<Place> places;
    places.reserve(script.list.size());
    std::size_t at = 0;
    bool wide = false;
    std::vector<StackRange> ranges;
    const auto lay_out = [&](const StencilPart& part, bool jumps) {
        if (part.size > room - at || (jumps && JumpBytes > room - at - part.size))
            return false;
#if defined(__aarch64__)
        if (part.size % 4)
            return false;
#endif
        add_ranges(ranges, all_.stack.subspan(part.stack, part.changes), at, part.size);
        at += part.size + (jumps ? JumpBytes : 0);
        return true;
    };
    std::size_t first = 0;
    const auto section = [&](std::size_t end) {
        at = aligned(at, 16);
        if (at > room || end > script.list.size())
            return false;
        for (auto i = first; i < end; ++i) {
            const auto& op = script.list[i];
            const StencilRow& s = all_.rows[op.stencil];
            const bool jump = s.first.goes_on && (op.next != i + 1 || i + 1 == end);
            places.push_back({at, 0, jump});
            if (!lay_out(s.first, jump))
                return false;
            wide |= s.wide;
        }
        for (auto i = first; i < end; ++i) {
            const StencilPart& cold = all_.rows[script.list[i].stencil].cold;
            if (cold.size) {
                places[i].cold = at;
                if (!lay_out(cold, cold.goes_on))
                    return false;
            }
        }
        first = end;
        return true;
    };
    for (const auto end : script.sections)
        if (!section(end))
            return nullptr;
    if (first < script.list.size() && !section(script.list.size()))
        return nullptr;

    // The whole block fits the entrance's direct call on both x86 and ARM64.
    const std::size_t entrance = aligned(at, 16);
    at = aligned(entrance + EntranceBytes, 64);
    struct Lists {
        std::size_t directory, children, priorities;
    };
    std::vector<Lists> lists;
    for (const Operations::Graph& g : script.graphs) {
        const auto count = g.children.size();
        if (at > room || count > (room - at) / sizeof(void*))
            return nullptr;
        const auto directory = at;
        if (indexed_)
            at += ((count + Section - 1) / Section) * sizeof(void*);
        const auto children = at;
        at += count * sizeof(void*);
        if (at > room || g.priorities.size() > (room - at) / sizeof(std::int32_t))
            return nullptr;
        lists.push_back({directory, children, at});
        at = aligned(at + g.priorities.size() * sizeof(std::int32_t), sizeof(void*));
    }
    const std::size_t table_at = aligned(at, 8);
    if (table_at > room)
        return nullptr;
    const auto table = frame_table(ranges, Entrance{static_cast<std::uint32_t>(entrance), wide}, at, table_at);
    if (table.size() > room - table_at)
        return nullptr;
    at = table_at + table.size();
    std::byte* const to = memory_->take(at);
    if (!to)
        return nullptr;

    const auto begin = [&](std::uint32_t operation) { return address(to + places[operation].first); };
    bool reached = true;
    const auto copy = [&](const Operations::Operation& o, const Place& place, const StencilPart& part, std::size_t where, bool jumps) {
        std::byte* const out = to + where;
        std::memcpy(out, all_.code.data() + part.at, part.size);
        if (jumps)
            reached &= jump(out + part.size, begin(o.next));
        const Operations::Graph& g = script.graphs[o.graph];
        for (const StencilHole& hole : all_.holes.subspan(part.holes, part.count)) {
            std::int64_t value = 0;
            switch (hole.what) {
            case What::Value:
                value = script.values[o.values + hole.n];
                if (hole.how == StencilHole::How::First16 || hole.how == StencilHole::How::Second16)
                    value = static_cast<std::uint32_t>(value);
                break;
            case What::Bit: value = static_cast<std::int64_t>(bit(script.values[o.values + hole.n], hole.how)); break;
            case What::BitLow: value = static_cast<std::uint32_t>(std::uint64_t{1} << script.values[o.values + hole.n]); break;
            case What::BitHigh: value = static_cast<std::int64_t>((std::uint64_t{1} << script.values[o.values + hole.n]) >> 32); break;
            case What::Next: value = begin(o.next); break;
            case What::Other: value = begin(o.other); break;
            case What::Graph: value = g.at; break;
            case What::Queue: value = g.queue; break;
            case What::Procedure: value = o.graph; break;
            case What::Children: value = address(to + lists[o.graph].directory); break;
            case What::Priorities: value = address(to + lists[o.graph].priorities); break;
            case What::Support: value = address(support_); break;
            case What::Own: value = address(to + place.first); break;
            case What::OwnCold: value = address(to + place.cold); break;
            }
            reached &= fill(out + hole.at, hole.how, value + hole.add);
        }
    };
    for (std::size_t i = 0; i < script.list.size(); ++i) {
        const Operations::Operation& o = script.list[i];
        const StencilRow& s = all_.rows[o.stencil];
        copy(o, places[i], s.first, places[i].first, places[i].jump);
        if (s.cold.size != 0)
            copy(o, places[i], s.cold, places[i].cold, s.cold.goes_on);
    }
    write_entrance(to + entrance, to + places[script.graphs[0].begin].first, wide);
    for (std::size_t g = 0; g < lists.size(); ++g) {
        const Operations::Graph& graph = script.graphs[g];
        if (indexed_) {
            for (std::size_t n = 0; n < graph.children.size(); n += Section) {
                const auto* const start = to + lists[g].children + n * sizeof(void*);
                std::memcpy(to + lists[g].directory + n / Section * sizeof start, &start, sizeof start);
            }
        }
        for (std::size_t n = 0; n < graph.children.size(); ++n) {
            const auto child = static_cast<std::intptr_t>(begin(graph.children[n]));
            std::memcpy(to + lists[g].children + n * sizeof child, &child, sizeof child);
        }
        if (!graph.priorities.empty())
            std::memcpy(to + lists[g].priorities, graph.priorities.data(), graph.priorities.size() * sizeof(std::int32_t));
    }
    std::ranges::copy(table, to + table_at);
    if (!finish(to, at, table_at, reached)) {
        memory_->discard(to);
        return nullptr;
    }
    bytes = at;
    return reinterpret_cast<lean::native::Function>(reinterpret_cast<std::uintptr_t>(to + entrance));
}

}  // namespace reck2::blocks
