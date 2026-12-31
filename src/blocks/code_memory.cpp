#include "code_memory.hpp"

#include <cstdint>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif __has_include(<sys/mman.h>)
#include <sys/mman.h>
#if defined(MAP_JIT) && defined(__aarch64__)
#define RECK2_CODE_OF_THE_SYSTEM  // memory for code is a kind of its own
#include <libkern/OSCacheControl.h>
#include <pthread.h>
#endif
#if !defined(MAP_FIXED_NOREPLACE)  // Linux; elsewhere the address is a wish
#define MAP_FIXED_NOREPLACE 0
#endif
#if !defined(MAP_NORESERVE)
#define MAP_NORESERVE 0
#endif
#endif

namespace reck2::blocks {

namespace {

// Of addresses. What is not taken costs nothing, but there are few below 2 GB.
constexpr std::size_t Reserved = 16u << 20;
static_assert(Reserved < (1u << 27));  // even the entrance's ARM64 bl reaches the entire pool
#if defined(__aarch64__)
constexpr std::size_t Page = 16384;  // Android has machines with pages of 4 KB and of 16 KB
#else
constexpr std::size_t Page = 4096;
#endif
constexpr std::size_t whole_pages(std::size_t bytes) { return (bytes + Page - 1) & ~(Page - 1); }

// What the system does: addresses there, if they are free; pages of them to write; those run and no longer written.
#if defined(_WIN32)
std::byte* reserve(std::uintptr_t at) {
    return static_cast<std::byte*>(VirtualAlloc(reinterpret_cast<void*>(at), Reserved, MEM_RESERVE, PAGE_NOACCESS));
}
void release(std::byte* first) { VirtualFree(first, 0, MEM_RELEASE); }
bool commit(std::byte* pages, std::size_t bytes) { return VirtualAlloc(pages, bytes, MEM_COMMIT, PAGE_READWRITE); }
bool run_only(std::byte* pages, std::size_t bytes) {
    DWORD before = 0;
    return VirtualProtect(pages, bytes, PAGE_EXECUTE_READ, &before) && FlushInstructionCache(GetCurrentProcess(), pages, bytes);
}
#elif defined(RECK2_CODE_OF_THE_SYSTEM)
// The system gives a program one kind of memory for code it makes, wherever it likes, and each thread either writes all of
// that or runs it.
std::byte* reserve(std::uintptr_t) {
    void* const there = mmap(nullptr, Reserved, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON | MAP_JIT, -1, 0);
    return there == MAP_FAILED ? nullptr : static_cast<std::byte*>(there);
}
void release(std::byte* first) { munmap(first, Reserved); }
bool commit(std::byte*, std::size_t) {
    pthread_jit_write_protect_np(0);
    return true;
}
bool run_only(std::byte* pages, std::size_t bytes) {
    pthread_jit_write_protect_np(1);
    sys_icache_invalidate(pages, bytes);
    return true;
}
#elif __has_include(<sys/mman.h>)
std::byte* reserve(std::uintptr_t at) {
    void* const there = mmap(reinterpret_cast<void*>(at), Reserved, PROT_NONE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
    if (there == MAP_FAILED)
        return nullptr;
    if (reinterpret_cast<std::uintptr_t>(there) == at)
        return static_cast<std::byte*>(there);
    munmap(there, Reserved);  // a kernel from before 4.17 takes the address for a wish
    return nullptr;
}
void release(std::byte* first) { munmap(first, Reserved); }
bool commit(std::byte* pages, std::size_t bytes) { return mprotect(pages, bytes, PROT_READ | PROT_WRITE) == 0; }
bool run_only(std::byte* pages, std::size_t bytes) {
    if (mprotect(pages, bytes, PROT_READ | PROT_EXEC) != 0)
        return false;
    __builtin___clear_cache(reinterpret_cast<char*>(pages), reinterpret_cast<char*>(pages + bytes));  // nothing on x64
    return true;
}
#else
std::byte* reserve(std::uintptr_t) { return nullptr; }
void release(std::byte*) {}
bool commit(std::byte*, std::size_t) { return false; }
bool run_only(std::byte*, std::size_t) { return false; }
#endif

}  // namespace

CodeMemory::CodeMemory() {
    for (std::uintptr_t at = 0x10000000; at + Reserved < 0x7fff0000 && !first_; at += 0x1000000)
        first_ = reserve(at);
}
CodeMemory::~CodeMemory() {
    if (first_)
        release(first_);
}
std::size_t CodeMemory::remaining() const { return first_ ? Reserved - used_ : 0; }

void CodeMemory::discard(std::byte* from) {
    const auto start = whole_pages(static_cast<std::size_t>(from - first_));
    if (start >= used_)
        return;
#if defined(_WIN32)
    if (!VirtualFree(first_ + start, used_ - start, MEM_DECOMMIT))
        return;
#endif
    used_ = start;
}

std::byte* CodeMemory::take(std::size_t bytes) {
    if (!bytes || bytes > remaining())
        return nullptr;
    bytes = whole_pages(bytes);
    if (!commit(first_ + used_, bytes))
        return nullptr;
    std::byte* const pages = first_ + used_;
    used_ += bytes;
    return pages;
}
bool CodeMemory::data([[maybe_unused]] std::byte* pages, [[maybe_unused]] std::size_t bytes) {
    if (reinterpret_cast<std::uintptr_t>(pages) % Page != 0)
        return false;  // sealing the support code must leave its data writable
#if defined(RECK2_CODE_OF_THE_SYSTEM)
    return mmap(pages, whole_pages(bytes), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0) == pages;
#else
    return true;
#endif
}
bool CodeMemory::seal(std::byte* pages, std::size_t bytes) { return run_only(pages, whole_pages(bytes)); }

}  // namespace reck2::blocks
