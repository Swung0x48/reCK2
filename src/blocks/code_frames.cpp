#include "code_frames.hpp"

#include <algorithm>
#include <cstring>
#include <initializer_list>
#include <map>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#elif defined(__linux__) && !defined(__ANDROID__)
// Of the compiler's library: a whole .eh_frame section, which it takes as it stands.
extern "C" void __register_frame(void* section);
extern "C" void __deregister_frame(void* section);
#elif defined(__APPLE__) || defined(__ANDROID__)
// Of LLVM's library, on macOS the system's and on Android a part of this program: one function's record of such a section.
extern "C" void __register_frame(const void* record);
extern "C" void __deregister_frame(const void* record);
#endif

namespace reck2::blocks {

#if defined(_WIN32) && defined(_M_IX86)

// Four registers are the caller's; the stack becomes a multiple of 16 bytes, for what sites keep there. The frame is the last
// thing on it before the call: that is where a stencil looks for it (RECK2_FRAME, blocks/stencil.hpp).
void write_entrance(std::byte* at, const std::byte* begin, bool) {
    unsigned char code[] = {
        0x53, 0x55, 0x57, 0x56,  // push ebx, ebp, edi, esi
        0x8b, 0x44, 0x24, 0x14,  // mov eax, [esp + 20]: the frame
        0x8b, 0xcc,              // mov ecx, esp
        0x83, 0xe4, 0xf0,        // and esp, -16
        0x83, 0xec, 0x08,        // sub esp, 8
        0x51, 0x50,              // push ecx, eax
        0x8b, 0x18,              // mov ebx, [eax]: the script's block
        0xe8, 0, 0, 0, 0,        // call begin
        0x8b, 0x64, 0x24, 0x04,  // mov esp, [esp + 4]
        0x5e, 0x5f, 0x5d, 0x5b,  // pop esi, edi, ebp, ebx
        0xc3,
    };
    constexpr std::size_t Distance = 21;
    const auto distance = static_cast<std::int32_t>(begin - (at + Distance + 4));
    std::memcpy(code + Distance, &distance, sizeof distance);
    std::memcpy(at, code, sizeof code);
}

// Nothing to say. The system looks for whoever takes an exception in a list on the stack that compiled code with a guard puts
// itself into, and does not ask whose code lies between; the guard puts the stack and its registers back itself.
std::vector<std::byte> frame_table(std::span<const StackRange>, std::optional<Entrance>, std::size_t, std::size_t) { return {}; }
KnownFrames::KnownFrames(std::byte* code, std::size_t) : table_(code) {}
KnownFrames::~KnownFrames() = default;

#elif defined(__aarch64__)

// preserve_none has its first two arguments in x20 and x21, and keeps only the frame and link registers.
void write_entrance(std::byte* at, const std::byte* begin, bool) {
    std::uint32_t code[] = {
        0xa9b57bfd, 0x910003fd,                          // stp x29, x30, [sp, #-176]!; mov x29, sp
        0xa90153f3, 0xa9025bf5, 0xa90363f7, 0xa9046bf9, 0xa90573fb,  // stp x19, x20, [sp, #16] to x27, x28
        0x6d0627e8, 0x6d072fea, 0x6d0837ec, 0x6d093fee,  // stp d8, d9, [sp, #96] to d14, d15
        0xaa0003f4, 0xf9400015,                          // mov x20, x0: the frame; ldr x21, [x0]: the script's block
        0x94000000,                                      // bl begin
        0x6d493fee, 0x6d4837ec, 0x6d472fea, 0x6d4627e8,  // and back
        0xa94573fb, 0xa9446bf9, 0xa94363f7, 0xa9425bf5, 0xa94153f3,
        0xa8cb7bfd, 0xd65f03c0,                          // ldp x29, x30, [sp], #176; ret
    };
    constexpr std::size_t Call = 13;
    code[Call] |= static_cast<std::uint32_t>((begin - (at + Call * sizeof code[0])) >> 2) & 0x03ffffff;
    std::memcpy(at, code, sizeof code);
}

// Records of an .eh_frame section, one function for all stencils and one for the entrance. Whatever calls something here has
// the frame register point at that and the link register on the stack, as everything on this system does, so no depths are asked for.
std::vector<std::byte> frame_table(std::span<const StackRange>, std::optional<Entrance> entrance, std::size_t bytes, std::size_t at) {
    constexpr int DefineStack = 0x0c, Saved = 0x80, SavedWide = 0x05;  // DW_CFA_def_cfa, _offset, _offset_extended
    constexpr int FrameRegister = 29, LinkRegister = 30, D0 = 64, PlaceHere = 0x1b;  // DW_EH_PE_pcrel | sdata4
    std::vector<std::byte> table;
    const auto put = [&table](std::initializer_list<int> all) {
        for (const int b : all)
            table.push_back(static_cast<std::byte>(b));
    };
    const auto word = [&table](std::size_t value) {
        const auto w = static_cast<std::uint32_t>(value);
        table.resize(table.size() + sizeof w);
        std::memcpy(table.data() + table.size() - sizeof w, &w, sizeof w);
    };
    const auto record = [&](const auto& content) {
        const std::size_t begin = table.size();
        word(0);
        content();
        while (table.size() % 8 != 0)
            put({0});  // DW_CFA_nop
        const auto length = static_cast<std::uint32_t>(table.size() - begin - 4);
        std::memcpy(table.data() + begin, &length, sizeof length);
    };
    const auto function = [&](std::size_t from, std::size_t size, const auto& registers) {
        record([&] {
            word(table.size());  // back to the first record
            word(from - (at + table.size()));
            word(size);
            put({0});
            registers();
        });
    };
    record([&] {
        word(0);
        put({1, 'z', 'R', 0, 1, 0x78, LinkRegister, 1, PlaceHere});  // offsets count in 1 and in -8
        put({DefineStack, FrameRegister, 16, Saved | LinkRegister, 1, Saved | FrameRegister, 2});
    });
    function(0, entrance ? entrance->at : bytes, [] {});
    if (entrance)
        function(entrance->at, EntranceBytes, [&] {
            put({DefineStack, FrameRegister, 0xb0, 1, Saved | FrameRegister, 22, Saved | LinkRegister, 21});
            for (int x = 19; x <= 28; ++x)
                put({Saved | x, 39 - x});
            for (int d = 8; d <= 15; ++d)
                put({SavedWide, D0 + d, 18 - d});
        });
    word(0);
    return table;
}

#if defined(__APPLE__) || defined(__ANDROID__)
namespace {

// The functions' records in the table, which are those that do not begin with a 0.
template <typename F>
void each_function(const std::byte* table, const F& one) {
    for (std::uint32_t head[2]; std::memcpy(head, table, sizeof head[0]), head[0] != 0; table += sizeof head[0] + head[0]) {
        std::memcpy(head, table, sizeof head);
        if (head[1] != 0)
            one(table);
    }
}

}  // namespace
#endif

#if defined(__linux__) && !defined(__ANDROID__)
KnownFrames::KnownFrames(std::byte* code, std::size_t table) : table_(code + table) { __register_frame(table_); }
KnownFrames::~KnownFrames() { __deregister_frame(table_); }
#else
KnownFrames::KnownFrames(std::byte* code, std::size_t table) : table_(code + table) {
    each_function(table_, [](const std::byte* record) { __register_frame(record); });
}
KnownFrames::~KnownFrames() {
    each_function(table_, [](const std::byte* record) { __deregister_frame(record); });
}
#endif

#else

namespace {

// What the way in pushes, in that order: the numbers of the registers in an instruction and in DWARF.
struct Pushed {
    int number, dwarf;
};
constexpr Pushed Kept[] = {{3, 3}, {5, 6}, {7, 5}, {6, 4}, {12, 12}, {13, 13}, {14, 14}, {15, 15}};  // rbx, rbp, rdi, rsi, r12 to r15
constexpr int FirstWide = 6, LastWide = 15, WideAt = 32;  // xmm registers, from [rsp + 32] on
constexpr int room(bool wide) { return wide ? 0xc8 : 0x28; }
#if !defined(_WIN32)
constexpr bool KeepsWide = false;  // nobody there keeps xmm registers
#else
constexpr bool KeepsWide = true;
#endif

class Bytes {
public:
    std::vector<std::byte> all;

    void put(std::initializer_list<int> bytes) {
        for (const int b : bytes)
            all.push_back(static_cast<std::byte>(b));
    }
    template <typename T>
    void word(T value) {
        const std::size_t at = all.size();
        all.resize(at + sizeof value);
        std::memcpy(all.data() + at, &value, sizeof value);
    }
    void align(std::size_t to, int with = 0) {
        while (all.size() % to != 0)
            put({with});
    }
};

// The entrance, and where in it the stack changes: behind each instruction that does it, by how much.
struct EntranceCode {
    Bytes code;
    struct Change {
        std::uint32_t at;
        int depth;
    };
    std::vector<Change> changes;
    std::vector<std::uint32_t> wide_kept;  // behind each store of an xmm register
    std::size_t call = 0;                  // the distance in the call

    explicit EntranceCode(bool wide) {
        int depth = 0;
        const auto changed = [&](int by) { changes.push_back({static_cast<std::uint32_t>(code.all.size()), depth += by}); };
        const auto push_or_pop = [&](int number, int opcode, int by) {
            if (number > 7)
                code.put({0x41});
            code.put({opcode + (number & 7)});
            changed(by);
        };
        for (const Pushed& p : Kept)
            push_or_pop(p.number, 0x50, 8);
        code.put({0x48, 0x81, 0xec, room(wide), 0, 0, 0});  // sub rsp, room
        changed(room(wide));
        if (wide)
            vectors(0x29);
#if defined(_WIN32)
        code.put({0x49, 0x89, 0xcc, 0x4c, 0x8b, 0x29});  // mov r12, rcx; mov r13, [rcx]
#else
        code.put({0x49, 0x89, 0xfc, 0x4c, 0x8b, 0x2f});  // the same with rdi
#endif
        code.put({0xe8});
        call = code.all.size();
        code.word(std::int32_t{0});
        if (wide)
            vectors(0x28);
        code.put({0x48, 0x81, 0xc4, room(wide), 0, 0, 0});  // add rsp, room
        changed(-room(wide));
        for (auto p = std::rbegin(Kept); p != std::rend(Kept); ++p)
            push_or_pop(p->number, 0x58, -8);
        code.put({0xc3});
    }

private:
    // movaps between them and their places; 0x29 stores, 0x28 loads.
    void vectors(int which) {
        for (int x = FirstWide; x <= LastWide; ++x) {
            if (x > 7)
                code.put({0x44});
            code.put({0x0f, which, 0x84 | (x & 7) << 3, 0x24, WideAt + (x - FirstWide) * 16, 0, 0, 0});
            if (which == 0x29)
                wide_kept.push_back(static_cast<std::uint32_t>(code.all.size()));
        }
    }
};

}  // namespace

void write_entrance(std::byte* at, const std::byte* begin, bool wide) {
    EntranceCode e(wide && KeepsWide);
    std::memcpy(at, e.code.all.data(), e.code.all.size());
    const auto distance = static_cast<std::int32_t>(begin - (at + e.call + 4));
    std::memcpy(at + e.call, &distance, sizeof distance);
}

#if defined(_WIN32) && defined(_M_X64)

namespace {

enum Unwind { PushNonvolatile = 0, AllocateLarge = 1, AllocateSmall = 2, SaveWide = 8 };

// UNWIND_INFO; `codes`: two bytes each, the last instruction first.
void unwind_info(Bytes& to, int version, std::uint32_t prologue, const Bytes& codes) {
    to.align(4);
    to.put({version, static_cast<int>(prologue), static_cast<int>(codes.all.size() / 2), 0});
    to.all.insert(to.all.end(), codes.all.begin(), codes.all.end());
}
void allocated(Bytes& codes, std::uint32_t behind, int bytes) {
    if (bytes <= 128) {
        codes.put({static_cast<int>(behind), AllocateSmall | (bytes / 8 - 1) << 4});
    } else {
        codes.put({static_cast<int>(behind), AllocateLarge});
        codes.word(static_cast<std::uint16_t>(bytes / 8));
    }
}

}  // namespace

// How many functions, the functions in order, what each has on the stack. A range is a function whose prologue is over when it
// begins. Its version is 2, because of one of version 1 the system would take a jump out of the range for its end.
std::vector<std::byte> frame_table(std::span<const StackRange> ranges, std::optional<Entrance> entrance, std::size_t, std::size_t at) {
    std::vector<RUNTIME_FUNCTION> functions;
    Bytes table;
    const std::size_t infos = sizeof(DWORD) + (ranges.size() + entrance.has_value()) * sizeof(RUNTIME_FUNCTION);
    const auto place = [&] {
        table.align(4);
        return static_cast<DWORD>(at + infos + table.all.size());
    };
    std::map<std::uint32_t, DWORD> by_depth;
    for (const StackRange& r : ranges) {
        const auto [info, fresh] = by_depth.try_emplace(r.depth);
        if (fresh) {
            info->second = place();
            Bytes codes;
            allocated(codes, 0, static_cast<int>(r.depth));
            unwind_info(table, 2, 0, codes);
        }
        functions.push_back({r.begin, r.end, {info->second}});
    }
    if (entrance) {
        const EntranceCode e(entrance->wide);
        Bytes codes;
        for (int x = LastWide; entrance->wide && x >= FirstWide; --x) {
            codes.put({static_cast<int>(e.wide_kept[x - FirstWide]), SaveWide | x << 4});
            codes.word(static_cast<std::uint16_t>((WideAt + (x - FirstWide) * 16) / 16));
        }
        allocated(codes, e.changes[std::size(Kept)].at, room(entrance->wide));
        for (std::size_t i = std::size(Kept); i-- > 0;)
            codes.put({static_cast<int>(e.changes[i].at), PushNonvolatile | Kept[i].number << 4});
        functions.push_back({entrance->at, static_cast<DWORD>(entrance->at + e.code.all.size()), {place()}});
        unwind_info(table, 1, entrance->wide ? e.wide_kept.back() : e.changes[std::size(Kept)].at, codes);
    }
    Bytes all;
    all.word(static_cast<DWORD>(functions.size()));
    for (const RUNTIME_FUNCTION& f : functions)
        all.word(f);
    all.all.insert(all.all.end(), table.all.begin(), table.all.end());
    return std::move(all.all);
}

KnownFrames::KnownFrames(std::byte* code, std::size_t table) : table_(code + table) {
    DWORD functions = 0;
    std::memcpy(&functions, table_, sizeof functions);
    if (functions != 0 && !RtlAddFunctionTable(reinterpret_cast<PRUNTIME_FUNCTION>(table_ + sizeof functions), functions, reinterpret_cast<DWORD64>(code)))
        table_ = nullptr;
}
KnownFrames::~KnownFrames() {
    if (table_)
        RtlDeleteFunctionTable(reinterpret_cast<PRUNTIME_FUNCTION>(table_ + sizeof(DWORD)));
}

#elif defined(__linux__) && defined(__x86_64__)

// An .eh_frame section with one function, all the code.
std::vector<std::byte> frame_table(std::span<const StackRange> ranges, std::optional<Entrance> entrance, std::size_t bytes, std::size_t at) {
    constexpr int DefineStack = 0x0c, StackIs = 0x0e, Advance = 0x04, Saved = 0x80;  // DW_CFA_def_cfa, _def_cfa_offset, _advance_loc4, _offset
    constexpr int StackPointer = 7, ReturnAddress = 16, PlaceHere = 0x1b;             // DW_EH_PE_pcrel | sdata4
    Bytes table;
    const auto record = [&](const auto& content) {
        const std::size_t begin = table.all.size();
        table.word(std::uint32_t{0});
        content();
        table.align(8);  // with DW_CFA_nop
        const auto length = static_cast<std::uint32_t>(table.all.size() - begin - 4);
        std::memcpy(table.all.data() + begin, &length, sizeof length);
    };
    record([&] {
        table.word(std::uint32_t{0});
        table.put({1, 'z', 'R', 0, 1, 0x78, ReturnAddress, 1, PlaceHere});  // offsets count in 1 and in -8
        table.put({DefineStack, StackPointer, 8, Saved | ReturnAddress, 1});
    });
    record([&] {
        table.word(static_cast<std::uint32_t>(table.all.size()));  // back to the first record
        table.word(-static_cast<std::int32_t>(at + table.all.size()));
        table.word(static_cast<std::uint32_t>(bytes));
        table.put({0});
        std::uint32_t here = 0;
        const auto stack = [&](std::uint32_t from, std::uint32_t depth) {
            table.put({Advance});
            table.word(from - here);
            here = from;
            table.put({StackIs});
            for (depth += 8; depth > 0x7f; depth >>= 7)
                table.put({static_cast<int>(depth & 0x7f) | 0x80});
            table.put({static_cast<int>(depth)});
        };
        for (std::size_t i = 0; i < ranges.size(); ++i) {
            stack(ranges[i].begin, ranges[i].depth);
            if (i + 1 == ranges.size() || ranges[i + 1].begin != ranges[i].end)
                stack(ranges[i].end, 0);
        }
        if (!entrance)
            return;
        std::size_t done = 0;
        for (const EntranceCode::Change& c : EntranceCode(false).changes) {
            stack(entrance->at + c.at, static_cast<std::uint32_t>(c.depth));
            if (done < std::size(Kept)) {
                table.put({Saved | Kept[done].dwarf, static_cast<int>(done) + 2});
                ++done;
            }
        }
    });
    table.word(std::uint64_t{0});
    return std::move(table.all);
}

KnownFrames::KnownFrames(std::byte* code, std::size_t table) : table_(code + table) {
    __register_frame(table_);
}
KnownFrames::~KnownFrames() {
    __deregister_frame(table_);
}

#else

std::vector<std::byte> frame_table(std::span<const StackRange>, std::optional<Entrance>, std::size_t, std::size_t) { return {}; }
KnownFrames::KnownFrames(std::byte*, std::size_t) : table_(nullptr) {}
KnownFrames::~KnownFrames() = default;

#endif

#endif

}  // namespace reck2::blocks
