#pragma once

// Nanoseconds a call: the least of many short runs taken in turn, on one core.

#include <algorithm>
#include <array>
#include <chrono>
#include <limits>

#ifdef _WIN32
#include <windows.h>
#endif

namespace block_check {

inline constexpr int kCalls = 200;
inline constexpr int kRuns = 600;

inline void hold_one_core() {
#ifdef _WIN32
    SetThreadAffinityMask(GetCurrentThread(), DWORD_PTR{1} << 4);
    SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
#endif
}

// One short run of each in turn, over and over.
template <class... F>
std::array<double, sizeof...(F)> nanoseconds(F&&... calls) {
    std::array<double, sizeof...(F)> least;
    least.fill(std::numeric_limits<double>::max());
    const auto run = [](auto& call) {
        const auto from = std::chrono::steady_clock::now();
        for (int i = 0; i < kCalls; ++i)
            call();
        const std::chrono::duration<double, std::nano> spent = std::chrono::steady_clock::now() - from;
        return spent.count() / kCalls;
    };
    for (int i = 0; i < kRuns; ++i) {
        std::size_t n = 0;
        ((least[n] = std::min(least[n], run(calls)), ++n), ...);
    }
    return least;
}

}  // namespace block_check
