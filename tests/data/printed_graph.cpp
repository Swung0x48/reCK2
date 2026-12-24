// Printed by src/lean/print_cpp.cpp; not to be edited. A behaviour is <kind>_<number>, a name in quotes its own in
// the script. In, Out: its ports. pIn, pOut, pLocal: its parameters; Value: one of no block here.
#include "reck2/lean/native_steps.hpp"
namespace {
namespace script_graph {
using namespace reck2::lean::native;
namespace Graph_0 {
inline constexpr std::uint32_t Number = 0;
inline constexpr std::uint32_t Procedure = 0;
inline constexpr std::uint32_t GraphAt = 16;
inline constexpr std::uint32_t QueueAt = 224;
inline constexpr std::uint32_t In_io0 = 96;
}
namespace Block_1 {
inline constexpr std::uint32_t Number = 1;
inline constexpr std::uint8_t Child = 0;  // of Graph_0
inline constexpr std::uint64_t Bit = std::uint64_t{1} << 0;
inline constexpr std::uint32_t In_io1 = 124;
inline constexpr std::uint32_t Out_0 = 128;
inline constexpr std::uint64_t Opened_0 = std::uint64_t{1} << 0;
}
namespace Graph_2 {
inline constexpr std::uint32_t Number = 2;
inline constexpr std::uint8_t Child = 1;  // of Graph_0
inline constexpr std::uint64_t Bit = std::uint64_t{1} << 1;
inline constexpr std::uint32_t Procedure = 1;
inline constexpr std::uint32_t GraphAt = 48;
inline constexpr std::uint32_t QueueAt = 320;
namespace Delay_0 {  // Block_3::Out_0 to Graph_2::Out_0
inline constexpr std::uint64_t Bit = std::uint64_t{1} << 0;
inline constexpr std::uint32_t Countdown = 160;
inline constexpr int Turns = 2;
}
namespace Delay_1 {  // Block_3::Out_1 to Block_4::In_io8
inline constexpr std::uint64_t Bit = std::uint64_t{1} << 1;
inline constexpr std::uint32_t Countdown = 164;
inline constexpr int Turns = 1;
}
inline constexpr std::uint32_t In_io3 = 148;
inline constexpr std::uint32_t Out_0 = 152;
inline constexpr std::uint64_t Opened_0 = std::uint64_t{1} << 0;
}
namespace Block_3 {
inline constexpr std::uint32_t Number = 3;
inline constexpr std::uint8_t Child = 0;  // of Graph_2
inline constexpr std::uint64_t Bit = std::uint64_t{1} << 0;
inline constexpr std::int32_t Priority = 0;
inline constexpr std::uint32_t In_io5 = 184;
inline constexpr std::uint32_t Out_0 = 188;
inline constexpr std::uint32_t Out_1 = 192;
inline constexpr std::uint64_t Opened_0 = std::uint64_t{1} << 0;
inline constexpr std::uint64_t Opened_1 = std::uint64_t{1} << 1;
}
namespace Block_4 {
inline constexpr std::uint32_t Number = 4;
inline constexpr std::uint8_t Child = 1;  // of Graph_2
inline constexpr std::uint64_t Bit = std::uint64_t{1} << 1;
inline constexpr std::int32_t Priority = 1;
inline constexpr std::uint32_t In_io8 = 212;
inline constexpr std::uint32_t Out_0 = 216;
inline constexpr std::uint64_t Opened_0 = std::uint64_t{1} << 0;
}
namespace Graph_2 {
inline bool run(const Frame& f) {
    std::byte* const s = f.s;
    [[maybe_unused]] Header& h = at<Header>(s, HeaderAt);
    Graph& g = at<Graph>(s, GraphAt);
    Queue& q = at<Queue>(s, QueueAt);
    std::uint64_t active = g.active, first = 0, queued = 0, late = 0;
    [[maybe_unused]] std::uint64_t opened = 0;
    std::uint32_t depth = 0;
    std::int32_t calls = 0;
    static constexpr std::int32_t priority[] = {Block_3::Priority, Block_4::Priority, };
    if (g.input) {
        g.input = 0;
        if (take(at<std::uint32_t>(s, Graph_2::In_io3))) {
            at<std::uint32_t>(s, Block_3::In_io5) = PortOn;
            active |= Block_3::Bit;
        }
    }
    first = active;
    queue_all(q, first, queued, depth);
next:
    std::uint32_t child;
    if (depth != 0) {
        child = q.child[--depth];
        queued &= ~(std::uint64_t{1} << child);
    } else if (first != 0) {
        child = static_cast<std::uint32_t>(std::countr_zero(first));
        first &= first - 1;
    } else {
        goto tail;
    }
    switch (child) {
    case Block_3::Child: goto Block_3;
    case Block_4::Child: goto Block_4;
    default: RECK2_NOWHERE;
    }
Block_3:
    if (calls++ > f.limit)
        f.host->never_ends(Procedure);
    save(g, q, active, first, queued, depth, late);
    h.at = Block_3::Number;
    active = f.host->call(Block_3::Number) ? active | Block_3::Bit : active & ~Block_3::Bit;
    if (h.changed != 0) [[unlikely]] {
        save(g, q, active, first, queued, depth, late);
        return f.host->left(Procedure, Block_3::Child, 0);
    }
    if (take(at<std::uint32_t>(s, Block_3::Out_0))) {
        wait(g, at<std::int16_t>(s, Graph_2::Delay_0::Countdown), Graph_2::Delay_0::Bit, Graph_2::Delay_0::Turns);
    }
    if (take(at<std::uint32_t>(s, Block_3::Out_1))) {
        late |= Graph_2::Delay_1::Bit;
    }
    goto next;
Block_4:
    if (calls++ > f.limit)
        f.host->never_ends(Procedure);
    save(g, q, active, first, queued, depth, late);
    h.at = Block_4::Number;
    active = f.host->call(Block_4::Number) ? active | Block_4::Bit : active & ~Block_4::Bit;
    if (h.changed != 0) [[unlikely]] {
        save(g, q, active, first, queued, depth, late);
        return f.host->left(Procedure, Block_4::Child, 0);
    }
    at<std::uint32_t>(s, Block_4::Out_0) = 0;
    goto next;
tail:
    if (late != 0) {
        if ((late & Graph_2::Delay_1::Bit) != 0) {
            at<std::uint32_t>(s, Block_4::In_io8) = PortOn;
            active |= Block_4::Bit;
        }
    }
    if (g.delayed != 0) {
        if (turn(g, at<std::int16_t>(s, Graph_2::Delay_0::Countdown), Graph_2::Delay_0::Bit)) {
            at<std::uint32_t>(s, Graph_2::Out_0) = PortOn;
        }
        if (turn(g, at<std::int16_t>(s, Graph_2::Delay_1::Countdown), Graph_2::Delay_1::Bit)) {
            at<std::uint32_t>(s, Block_4::In_io8) = PortOn;
            active |= Block_4::Bit;
        }
    }
    g.active = active;
    return (active | g.waiting | g.delayed) != 0;
}
}
namespace Graph_0 {
inline bool run(const Frame& f) {
    std::byte* const s = f.s;
    [[maybe_unused]] Header& h = at<Header>(s, HeaderAt);
    Graph& g = at<Graph>(s, GraphAt);
    Queue& q = at<Queue>(s, QueueAt);
    std::uint64_t active = g.active, first = 0, queued = 0, late = 0;
    [[maybe_unused]] std::uint64_t opened = 0;
    std::uint32_t depth = 0;
    std::int32_t calls = 0;
    if (g.input) {
        g.input = 0;
        if (take(at<std::uint32_t>(s, Graph_0::In_io0))) {
            at<std::uint32_t>(s, Block_1::In_io1) = PortOn;
            active |= Block_1::Bit;
        }
    }
    first = active;
next:
    std::uint32_t child;
    if (depth != 0) {
        child = q.child[--depth];
        queued &= ~(std::uint64_t{1} << child);
    } else if (first != 0) {
        child = static_cast<std::uint32_t>(std::countr_zero(first));
        first &= first - 1;
    } else {
        goto tail;
    }
    switch (child) {
    case Block_1::Child: goto Block_1;
    case Graph_2::Child: goto Graph_2;
    default: RECK2_NOWHERE;
    }
Block_1:
    if (calls++ > f.limit)
        f.host->never_ends(Procedure);
    save(g, q, active, first, queued, depth, late);
    h.at = Block_1::Number;
    active = f.host->call(Block_1::Number) ? active | Block_1::Bit : active & ~Block_1::Bit;
    if (h.changed != 0) [[unlikely]] {
        save(g, q, active, first, queued, depth, late);
        return f.host->left(Procedure, Block_1::Child, 0);
    }
    if (take(at<std::uint32_t>(s, Block_1::Out_0))) {
        at<std::uint32_t>(s, Graph_2::In_io3) = PortOn;
        active |= Graph_2::Bit;
        if (((first | queued) & Graph_2::Bit) == 0) {
            q.child[depth++] = Graph_2::Child, queued |= Graph_2::Bit;
        }
        at<Graph>(s, Graph_2::GraphAt).input = 1;
    }
    goto next;
Graph_2:
    if (calls++ > f.limit)
        f.host->never_ends(Procedure);
    save(g, q, active, first, queued, depth, late);
    RECK2_VISITED(f, Graph_2::Number);
    active = Graph_2::run(f) ? active | Graph_2::Bit : active & ~Graph_2::Bit;
    if (h.changed != 0) [[unlikely]] {
        save(g, q, active, first, queued, depth, late);
        return f.host->left(Procedure, Graph_2::Child, 0);
    }
    at<std::uint32_t>(s, Graph_2::Out_0) = 0;
    goto next;
tail:
    g.active = active;
    return (active | g.waiting | g.delayed) != 0;
}
}
inline void prepare() {
}
constexpr std::uint32_t Key[] = {
1538084617,5,1,0,0,0,0,0,0,0,2,0,1,2,1,2,2,1,2,0,0,0,0,0,
0,0,1,1,2,0,0,0,0,1,0,0,0,0,0,0,1,4,3,2,3,4,2,3,
4,2,3,4,0,0,0,0,0,0,0,2,2,6,7,0,0,0,0,0,1,0,0,0,
0,3,1,9,0,0,0,0,10,0,1,0,96,1,1,0,124,1,0,1,1,128,2,1,
0,148,2,0,0,152,3,1,0,184,3,0,1,3,188,3,0,1,4,192,4,1,0,212,
4,0,0,216,5,0,1,0,100,2,3,0,104,3,5,0,156,6,4,2,160,7,8,1,
164,16,224,48,320,1,
};
constexpr Module module = {Key, Graph_0::run, prepare};
}
}
RECK2_MODULE_ENTRY([[maybe_unused]] const void* engine) {
    return &script_graph::module;
}
