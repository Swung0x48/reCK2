// Printed by src/lean/print_cpp.cpp; not to be edited. A behavior is <kind>_<number>, a name in quotes its own in
// the script. In, Out: its ports. pIn, pOut, pLocal: its parameters; Value: one of no block here.
#include "reck2/blocks/module.hpp"
#include "headers/Logics/Behaviors/BinarySwitch.cpp"
#include "reck2/blocks/site_view.hpp"
namespace {
namespace script_site {
using namespace reck2::lean::native;
inline constexpr InBlock Value_0 = 4000;  // Binary_Switch_3 pIn_0
inline constexpr int Value_0_size = 4;
inline constexpr InBlock Value_1 = 4004;  // from Binary_Switch_3 pOut_0
inline constexpr int Value_1_size = 4;
namespace Graph_0 {
inline constexpr std::uint32_t Number = 0;
inline constexpr std::uint32_t Procedure = 0;
inline constexpr std::uint32_t GraphAt = 0;
inline constexpr std::uint32_t QueueAt = 1000;
inline constexpr std::uint32_t In_io0 = 2000;
}
namespace Block_1 {
inline constexpr std::uint32_t Number = 1;
inline constexpr std::uint8_t Child = 0;  // of Graph_0
inline constexpr std::uint64_t Bit = std::uint64_t{1} << 0;
inline constexpr std::uint32_t In_io1 = 2004;
inline constexpr std::uint32_t Out_0 = 2008;
inline constexpr std::uint64_t Opened_0 = std::uint64_t{1} << 0;
}
namespace Graph_2 {
inline constexpr std::uint32_t Number = 2;
inline constexpr std::uint8_t Child = 1;  // of Graph_0
inline constexpr std::uint64_t Bit = std::uint64_t{1} << 1;
inline constexpr std::uint32_t Procedure = 1;
inline constexpr std::uint32_t GraphAt = 32;
inline constexpr std::uint32_t QueueAt = 1096;
namespace Delay_0 {  // Binary_Switch_3::Out_0 to Graph_2::Out_0
inline constexpr std::uint64_t Bit = std::uint64_t{1} << 0;
inline constexpr std::uint32_t CountdownAt = 3012;
inline constexpr int Turns = 2;
}
namespace Delay_1 {  // Binary_Switch_3::Out_1 to Block_4::In_io8
inline constexpr std::uint64_t Bit = std::uint64_t{1} << 1;
inline constexpr std::uint32_t CountdownAt = 3016;
inline constexpr int Turns = 1;
}
inline constexpr std::uint32_t In_io3 = 2012;
inline constexpr std::uint32_t Out_0 = 2016;
inline constexpr std::uint64_t Opened_0 = std::uint64_t{1} << 0;
}
namespace Binary_Switch_3 {
inline constexpr std::uint32_t Number = 3;
inline constexpr std::uint8_t Child = 0;  // of Graph_2
inline constexpr std::uint64_t Bit = std::uint64_t{1} << 0;
inline constexpr std::int32_t Priority = 0;
inline constexpr std::uint32_t In_0 = 2020;
inline constexpr std::uint32_t Out_0 = 2024;
inline constexpr std::uint32_t Out_1 = 2028;
inline constexpr std::uint64_t Opened_0 = std::uint64_t{1} << 0;
inline constexpr std::uint64_t Opened_1 = std::uint64_t{1} << 1;
inline constexpr ByAddress pOut_0 = 0;
inline constexpr int pOut_0_size = 4;
}
namespace Block_4 {
inline constexpr std::uint32_t Number = 4;
inline constexpr std::uint8_t Child = 1;  // of Graph_2
inline constexpr std::uint64_t Bit = std::uint64_t{1} << 1;
inline constexpr std::int32_t Priority = 1;
inline constexpr std::uint32_t In_io8 = 2032;
inline constexpr std::uint32_t Out_0 = 2036;
inline constexpr std::uint64_t Opened_0 = std::uint64_t{1} << 0;
}
namespace Binary_Switch_3 {
inline constexpr int Inputs = 2, Outputs = 1, Ports = 1, Locals = 1;
inline constexpr InBlock pIn_0 = Value_0;
inline constexpr int pIn_0_size = Value_0_size;
RECK2_INLINE const std::byte* in_at([[maybe_unused]] State s, [[maybe_unused]] Refs ref, int i) {
    switch (i) {
    case 0: return s + pIn_0;
    default: return nullptr;
    }
}
RECK2_INLINE constexpr int in_size(int i) {
    switch (i) {
    case 1: return NoSource;
    default: return pIn_0_size;
    }
}
RECK2_INLINE CKGUID in_type(int i) {
    switch (i) {
    default: return CKGUID(0x0, 0x0);
    }
}
RECK2_INLINE bool from_float([[maybe_unused]] CKGUID type) { return false; }
RECK2_INLINE const std::byte* out_at([[maybe_unused]] State s, [[maybe_unused]] Refs ref, int i) {
    switch (i) {
    case 0: return static_cast<const std::byte*>(ref[pOut_0]);
    default: return nullptr;
    }
}
RECK2_INLINE constexpr int out_size(int i) {
    switch (i) {
    case 0: return pOut_0_size;
    default: return 0;
    }
}
RECK2_INLINE CKGUID out_type(int i) {
    switch (i) {
    case 0: return CKGUID(0x0, 0x0);
    default: return CKGUID(0, 0);
    }
}
RECK2_INLINE constexpr CK_CLASSID out_class(int i) {
    switch (i) {
    default: return 0;
    }
}
inline constexpr InBlock pOut_0_copy_0 = Value_1;
inline constexpr int pOut_0_copy_0_size = Value_1_size;
RECK2_INLINE void send([[maybe_unused]] State s, [[maybe_unused]] Refs ref, int i) {
    switch (i) {
    case 0: write(s + pOut_0_copy_0, static_cast<const std::byte*>(ref[pOut_0]), pOut_0_copy_0_size); return;
    default: return;
    }
}
RECK2_INLINE const std::byte* local_at([[maybe_unused]] State s, [[maybe_unused]] Refs ref, int i) {
    switch (i) {
    default: return nullptr;
    }
}
RECK2_INLINE constexpr int local_size(int i) {
    switch (i) {
    default: return 0;
    }
}
RECK2_INLINE const std::byte* target_at([[maybe_unused]] State s, [[maybe_unused]] Refs ref, int i) {
    switch (i) {
    default: return nullptr;
    }
}
RECK2_INLINE constexpr int target_size(int i) {
    switch (i) {
    default: return 0;
    }
}
inline constexpr CK_CLASSID TargetClass = 0;
RECK2_INLINE std::uint32_t& port([[maybe_unused]] State s, [[maybe_unused]] const Header& h, int i) {
    switch (i) {
    case 0: return own_state<std::uint32_t>(s, In_0);
    default: RECK2_NOWHERE;
    }
}
RECK2_INLINE void* manager([[maybe_unused]] Refs ref) { return nullptr; }
inline constexpr int Operation[2] = {0, 0};  // which one, whether its arguments change places
#include "reck2/blocks/site_view.inc"
RECK2_INLINE int BinarySwitch(const CKBehaviorContext&);
#include "Logics/Behaviors/BinarySwitch.cpp"
RECK2_SITE(BinarySwitch)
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
    static constexpr std::int32_t priority[] = {Binary_Switch_3::Priority, Block_4::Priority, };
    if (take(own_state<std::uint32_t>(s, Graph_2::In_io3))) {
        own_state<std::uint32_t>(s, Binary_Switch_3::In_0) = PortOn;
        active |= Binary_Switch_3::Bit;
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
    case Binary_Switch_3::Child: goto Binary_Switch_3;
    case Block_4::Child: goto Block_4;
    default: RECK2_NOWHERE;
    }
Binary_Switch_3:
    save(g, q, active, first, queued, depth, late, calls);
    if (calls++ > f.limit) [[unlikely]]
        return never_ends(f, q, Procedure, Binary_Switch_3::Child);
    h.at = Binary_Switch_3::Number;
    h.opened = 0;
    RECK2_VISITED(f, Binary_Switch_3::Number);
    again = Binary_Switch_3::site(f, Binary_Switch_3::Number, opened);
    if (h.changed != 0) [[unlikely]]
        return f.host->left(Procedure, Binary_Switch_3::Child, h.opened, again);
    active = again ? active | Binary_Switch_3::Bit : active & ~Binary_Switch_3::Bit;
    if ((opened & Binary_Switch_3::Opened_0) != 0) {
        wait(own_state<Countdown>(s, Graph_2::Delay_0::CountdownAt), Graph_2::Delay_0::Turns);
    }
    if ((opened & Binary_Switch_3::Opened_1) != 0) {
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
1779711439,5,1,0,0,0,0,0,0,0,2,0,1,2,1,2,2,1,2,0,0,0,0,0,
0,0,1,1,2,0,0,0,0,1,0,0,0,0,0,0,1,4,3,2,3,4,2,3,
4,2,3,4,0,0,0,3947915521,2555051212,65536,0,0,2,6,7,0,0,0,1,2,1,4000,4,0,
0,0,0,0,3,0,0,0,0,0,0,0,1,2,0,4,0,0,0,0,1,1,4004,4,
1,0,0,0,0,0,0,0,0,1,2020,0,0,0,0,0,0,0,0,1,0,0,0,0,
1,1,9,0,0,0,0,10,0,1,0,2000,1,1,0,2004,1,0,1,1,2008,2,1,0,
2012,2,0,0,2016,3,1,0,2020,3,0,1,3,2024,3,0,1,4,2028,4,1,0,2032,4,
0,0,2036,5,0,1,0,3000,2,3,0,3004,3,5,0,3008,6,4,2,3012,7,8,1,3016,
0,1000,32,1096,1,
};
}
}
extern const reck2::lean::native::Code reck2_code_tested;
const reck2::lean::native::Code reck2_code_tested = {script_site::Key, script_site::Graph_0::run, script_site::prepare};
