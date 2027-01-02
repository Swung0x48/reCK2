// Printed by src/lean/print_cpp.cpp; not to be edited. A behavior is <kind>_<number>, a name in quotes its own in
// the script. In, Out: its ports. pIn, pOut, pLocal: its parameters; Value: one of no block here.
#include "reck2/lean/native_steps.hpp"
namespace {
namespace script_graph {
using namespace reck2::lean::native;
namespace Graph_0 {
inline constexpr std::uint32_t Number = 0;
inline constexpr std::uint32_t Procedure = 0;
inline constexpr std::uint32_t GraphAt = 40;
inline constexpr std::uint32_t QueueAt = 16;
inline constexpr std::uint32_t In_io0 = 24;
}
namespace Block_1 {
inline constexpr std::uint32_t Number = 1;
inline constexpr std::uint8_t Child = 0;  // of Graph_0
inline constexpr std::uint64_t Bit = std::uint64_t{1} << 0;
inline constexpr std::uint32_t In_io1 = 80;
inline constexpr std::uint32_t Out_0 = 84;
inline constexpr std::uint64_t Opened_0 = std::uint64_t{1} << 0;
}
namespace Graph_2 {
inline constexpr std::uint32_t Number = 2;
inline constexpr std::uint8_t Child = 1;  // of Graph_0
inline constexpr std::uint64_t Bit = std::uint64_t{1} << 1;
inline constexpr std::uint32_t Procedure = 1;
inline constexpr std::uint32_t GraphAt = 136;
inline constexpr std::uint32_t QueueAt = 112;
namespace Delay_0 {  // Block_3::Out_0 to Graph_2::Out_0
inline constexpr std::uint64_t Bit = std::uint64_t{1} << 0;
inline constexpr std::uint32_t CountdownAt = 124;
inline constexpr int Turns = 2;
}
namespace Delay_1 {  // Block_3::Out_1 to Block_4::In_io8
inline constexpr std::uint64_t Bit = std::uint64_t{1} << 1;
inline constexpr std::uint32_t CountdownAt = 128;
inline constexpr int Turns = 1;
}
inline constexpr std::uint32_t In_io3 = 112;
inline constexpr std::uint32_t Out_0 = 116;
inline constexpr std::uint64_t Opened_0 = std::uint64_t{1} << 0;
}
namespace Block_3 {
inline constexpr std::uint32_t Number = 3;
inline constexpr std::uint8_t Child = 0;  // of Graph_2
inline constexpr std::uint64_t Bit = std::uint64_t{1} << 0;
inline constexpr std::int32_t Priority = 0;
inline constexpr std::uint32_t In_io5 = 176;
inline constexpr std::uint32_t Out_0 = 180;
inline constexpr std::uint32_t Out_1 = 184;
inline constexpr std::uint64_t Opened_0 = std::uint64_t{1} << 0;
inline constexpr std::uint64_t Opened_1 = std::uint64_t{1} << 1;
}
namespace Block_4 {
inline constexpr std::uint32_t Number = 4;
inline constexpr std::uint8_t Child = 1;  // of Graph_2
inline constexpr std::uint64_t Bit = std::uint64_t{1} << 1;
inline constexpr std::int32_t Priority = 1;
inline constexpr std::uint32_t In_io8 = 216;
inline constexpr std::uint32_t Out_0 = 220;
inline constexpr std::uint64_t Opened_0 = std::uint64_t{1} << 0;
}
namespace Graph_2 {
inline bool run(const Frame& f) {
    const std::byte* const s = f.s;
    [[maybe_unused]] Header& h = at<Header>(f.scratch, HeaderAt);
    Graph& g = own_state<Graph>(s, GraphAt);
    Queue& q = at<Queue>(f.scratch, QueueAt);
    std::uint64_t active = g.active, first = 0, queued = 0, late = 0;
    [[maybe_unused]] std::uint64_t opened = 0;
    [[maybe_unused]] bool again = false;
    std::uint32_t depth = 0;
    std::int32_t calls = 0;
    static constexpr std::int32_t priority[] = {Block_3::Priority, Block_4::Priority, };
    if (take(own_state<std::uint32_t>(s, Graph_2::In_io3))) {
        own_state<std::uint32_t>(s, Block_3::In_io5) = PortOn;
        active |= Block_3::Bit;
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
    save(g, q, active, first, queued, depth, late, calls);
    if (calls++ > f.limit) [[unlikely]]
        return never_ends(f, q, Procedure, Block_3::Child);
    h.at = Block_3::Number;
    again = f.host->call(Block_3::Number);
    if (h.changed != 0) [[unlikely]]
        return f.host->left(Procedure, Block_3::Child, 0, again);
    active = again ? active | Block_3::Bit : active & ~Block_3::Bit;
    if (take(own_state<std::uint32_t>(s, Block_3::Out_0))) {
        wait(own_state<Countdown>(s, Graph_2::Delay_0::CountdownAt), Graph_2::Delay_0::Turns);
    }
    if (take(own_state<std::uint32_t>(s, Block_3::Out_1))) {
        late |= Graph_2::Delay_1::Bit;
    }
    goto next;
Block_4:
    save(g, q, active, first, queued, depth, late, calls);
    if (calls++ > f.limit) [[unlikely]]
        return never_ends(f, q, Procedure, Block_4::Child);
    h.at = Block_4::Number;
    again = f.host->call(Block_4::Number);
    if (h.changed != 0) [[unlikely]]
        return f.host->left(Procedure, Block_4::Child, 0, again);
    active = again ? active | Block_4::Bit : active & ~Block_4::Bit;
    own_state<std::uint32_t>(s, Block_4::Out_0) = 0;
    goto next;
tail:
    if (late != 0) {
        if ((late & Graph_2::Delay_1::Bit) != 0 && due(own_state<Countdown>(s, Graph_2::Delay_1::CountdownAt), Graph_2::Delay_1::Turns)) {
            own_state<std::uint32_t>(s, Block_4::In_io8) = PortOn;
            active |= Block_4::Bit;
        }
    }
    std::uint32_t waits = at<Countdown>(s, Graph_2::Delay_0::CountdownAt).waiting | at<Countdown>(s, Graph_2::Delay_1::CountdownAt).waiting;
    if (waits != 0) {
        waits = 0;
        if (turn(own_state<Countdown>(s, Graph_2::Delay_0::CountdownAt), waits)) {
            own_state<std::uint32_t>(s, Graph_2::Out_0) = PortOn;
        }
        if (turn(own_state<Countdown>(s, Graph_2::Delay_1::CountdownAt), waits)) {
            own_state<std::uint32_t>(s, Block_4::In_io8) = PortOn;
            active |= Block_4::Bit;
        }
    }
    g.active = active;
    return (active | g.waiting | waits) != 0;
}
}
namespace Graph_0 {
inline bool run(const Frame& f) {
    const std::byte* const s = f.s;
    [[maybe_unused]] Header& h = at<Header>(f.scratch, HeaderAt);
    Graph& g = own_state<Graph>(s, GraphAt);
    Queue& q = at<Queue>(f.scratch, QueueAt);
    std::uint64_t active = g.active, first = 0, queued = 0, late = 0;
    [[maybe_unused]] std::uint64_t opened = 0;
    [[maybe_unused]] bool again = false;
    std::uint32_t depth = 0;
    std::int32_t calls = 0;
    if (take(own_state<std::uint32_t>(s, Graph_0::In_io0))) {
        own_state<std::uint32_t>(s, Block_1::In_io1) = PortOn;
        active |= Block_1::Bit;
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
    save(g, q, active, first, queued, depth, late, calls);
    if (calls++ > f.limit) [[unlikely]]
        return never_ends(f, q, Procedure, Block_1::Child);
    h.at = Block_1::Number;
    again = f.host->call(Block_1::Number);
    if (h.changed != 0) [[unlikely]]
        return f.host->left(Procedure, Block_1::Child, 0, again);
    active = again ? active | Block_1::Bit : active & ~Block_1::Bit;
    if (take(own_state<std::uint32_t>(s, Block_1::Out_0))) {
        own_state<std::uint32_t>(s, Graph_2::In_io3) = PortOn;
        active |= Graph_2::Bit;
        if (((first | queued) & Graph_2::Bit) == 0) {
            q.child[depth++] = Graph_2::Child, queued |= Graph_2::Bit;
        }
    }
    goto next;
Graph_2:
    save(g, q, active, first, queued, depth, late, calls);
    if (calls++ > f.limit) [[unlikely]]
        return never_ends(f, q, Procedure, Graph_2::Child);
    RECK2_VISITED(f, Graph_2::Number);
    again = Graph_2::run(f);
    if (h.changed != 0) [[unlikely]]
        return f.host->left(Procedure, Graph_2::Child, 0, again);
    active = again ? active | Graph_2::Bit : active & ~Graph_2::Bit;
    own_state<std::uint32_t>(s, Graph_2::Out_0) = 0;
    goto next;
tail:
    g.active = active;
    return (active | g.waiting) != 0;
}
}
inline void prepare() {
}
constexpr std::uint32_t Key[] = {
3131893834,5,1,0,0,0,0,0,0,0,2,0,1,2,1,2,2,1,2,0,0,0,0,0,
0,0,1,1,2,0,0,0,0,1,0,0,0,0,0,0,1,4,3,2,3,4,2,3,
4,2,3,4,0,0,0,0,0,0,0,1,2,6,7,0,0,0,0,0,1,0,0,0,
0,1,1,9,0,0,0,0,10,0,1,0,24,1,1,0,80,1,0,1,1,84,2,1,
0,112,2,0,0,116,3,1,0,176,3,0,1,3,180,3,0,1,4,184,4,1,0,216,
4,0,0,220,5,0,1,0,28,2,3,0,32,3,5,0,120,6,4,2,124,7,8,1,
128,40,16,136,112,1,
};
}
}
extern const reck2::lean::native::Code reck2_code_tested;
const reck2::lean::native::Code reck2_code_tested = {script_graph::Key, script_graph::Graph_0::run, script_graph::prepare};
