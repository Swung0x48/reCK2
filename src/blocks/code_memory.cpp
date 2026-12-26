#include "code_memory.hpp"

#include <cstdint>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace reck2::blocks {

#if defined(_WIN32) && defined(_M_X64)

namespace {
constexpr std::size_t Reserved = 64u << 20;  // of addresses; what is not taken costs nothing
constexpr std::size_t Page = 4096;
}  // namespace

CodeMemory::CodeMemory() {
    for (std::uintptr_t at = 0x10000000; at + Reserved < 0x7fff0000 && !first_; at += 0x1000000)
        first_ = static_cast<std::byte*>(VirtualAlloc(reinterpret_cast<void*>(at), Reserved, MEM_RESERVE, PAGE_NOACCESS));
}
CodeMemory::~CodeMemory() {
    if (first_)
        VirtualFree(first_, 0, MEM_RELEASE);
}
std::byte* CodeMemory::take(std::size_t bytes) {
    bytes = (bytes + Page - 1) & ~(Page - 1);
    if (!first_ || bytes > Reserved - used_ || !VirtualAlloc(first_ + used_, bytes, MEM_COMMIT, PAGE_READWRITE))
        return nullptr;
    std::byte* const pages = first_ + used_;
    used_ += bytes;
    return pages;
}
bool CodeMemory::seal(std::byte* pages, std::size_t bytes) {
    DWORD before = 0;
    return VirtualProtect(pages, bytes, PAGE_EXECUTE_READ, &before) && FlushInstructionCache(GetCurrentProcess(), pages, bytes);
}

#else

CodeMemory::CodeMemory() = default;
CodeMemory::~CodeMemory() = default;
std::byte* CodeMemory::take(std::size_t) { return nullptr; }
bool CodeMemory::seal(std::byte*, std::size_t) { return false; }

#endif

}  // namespace reck2::blocks
