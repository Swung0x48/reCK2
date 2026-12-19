#pragma once

// The two sorts CK uses on behaviour lists. Each follows a VxMath function step
// for step, because the order of equal keys is part of the program:
//
// - quick_sort: XArray::Sort, which in Ballanced is XDeterministicQSort
//   (VxMath/include/XDeterministicSort.h), a reimplementation of the Microsoft C
//   runtime's qsort. Unstable. Used, under the default RECK2_SORT, for a
//   graph's sub-behaviours (CKBehavior::AddSubBehavior, SortSubs).
// - bubble_sort: XArray::BubbleSort (VxMath/include/XArray.h). Stable. Used for
//   an object's scripts (CKBeObject::SortScripts).
//
// `compare(a, b)` returns an int like a qsort comparison: negative, zero or
// positive.
//
// Where CK uses its unstable quicksort, code calls ck_qsort, which the build
// option RECK2_SORT points at one of the sorts here (SortOptions, at the end;
// graph-bytecode.md section 4). The default, "original", is quick_sort: the
// retail CK2.dll calls qsort from the system MSVCRT.dll, and that qsort gave the
// same permutations as XDeterministicQSort on random arrays with ties
// (graph-bytecode.md section 9).

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string_view>
#include <utility>
#include <vector>

namespace reck2::program {

namespace detail {

// XDeterministicShortSort: selection sort of [lo, hi], moving the largest
// element to the end of the range on every pass.
template <typename T, typename Compare>
void short_sort(std::vector<T>& a, std::size_t lo, std::size_t hi, Compare& compare) {
    while (hi > lo) {
        std::size_t max = lo;
        for (std::size_t p = lo + 1; p <= hi; ++p) {
            if (compare(a[p], a[max]) > 0)
                max = p;
        }
        std::swap(a[max], a[hi]);
        --hi;
    }
}

}  // namespace detail

// XDeterministicQSort, step for step: median of three around the middle element,
// selection sort below 9 elements, the smaller part pushed on an explicit stack.
// Element pointers become indices; the pointer comparisons keep their order.
template <typename T, typename Compare>
void quick_sort(std::vector<T>& a, Compare compare) {
    constexpr std::size_t Cutoff = 8;
    // The smaller part goes on the stack, so its depth stays below log2 of the
    // size; 62 covers any vector on 32-bit and 64-bit targets alike.
    constexpr std::size_t StackSize = 62;
    if (a.size() < 2)
        return;

    std::size_t lostk[StackSize];
    std::size_t histk[StackSize];
    int stkptr = 0;
    std::size_t lo = 0;
    std::size_t hi = a.size() - 1;

    for (;;) {
        const std::size_t size = hi - lo + 1;
        if (size <= Cutoff) {
            detail::short_sort(a, lo, hi, compare);
        } else {
            std::size_t mid = lo + size / 2;
            if (compare(a[lo], a[mid]) > 0)
                std::swap(a[lo], a[mid]);
            if (compare(a[lo], a[hi]) > 0)
                std::swap(a[lo], a[hi]);
            if (compare(a[mid], a[hi]) > 0)
                std::swap(a[mid], a[hi]);

            // loguy and higuy as in the original. higuy can step to lo - 1
            // only when lo is 0 in the second scan below, which the original
            // also allows (it stops at lo); signed indices keep that exact.
            std::ptrdiff_t loguy = static_cast<std::ptrdiff_t>(lo);
            std::ptrdiff_t higuy = static_cast<std::ptrdiff_t>(hi);
            const auto at = [&a](std::ptrdiff_t i) -> T& { return a[static_cast<std::size_t>(i)]; };
            const auto smid = [&mid]() { return static_cast<std::ptrdiff_t>(mid); };
            const auto shi = static_cast<std::ptrdiff_t>(hi);
            const auto slo = static_cast<std::ptrdiff_t>(lo);

            for (;;) {
                if (smid() > loguy) {
                    do {
                        ++loguy;
                    } while (loguy < smid() && compare(at(loguy), at(smid())) <= 0);
                }
                if (smid() <= loguy) {
                    do {
                        ++loguy;
                    } while (loguy <= shi && compare(at(loguy), at(smid())) <= 0);
                }
                do {
                    --higuy;
                } while (higuy > smid() && compare(at(higuy), at(smid())) > 0);

                if (higuy < loguy)
                    break;
                std::swap(at(loguy), at(higuy));
                // If the partition element moved, follow it.
                if (smid() == higuy)
                    mid = static_cast<std::size_t>(loguy);
            }

            // Skip the elements equal to the partition element.
            ++higuy;
            if (smid() < higuy) {
                do {
                    --higuy;
                } while (higuy > smid() && compare(at(higuy), at(smid())) == 0);
            }
            if (smid() >= higuy) {
                do {
                    --higuy;
                } while (higuy > slo && compare(at(higuy), at(smid())) == 0);
            }

            // Sort [lo, higuy] and [loguy, hi], the smaller one first.
            if (higuy - slo >= shi - loguy) {
                if (slo < higuy) {
                    lostk[stkptr] = lo;
                    histk[stkptr] = static_cast<std::size_t>(higuy);
                    ++stkptr;
                }
                if (loguy < shi) {
                    lo = static_cast<std::size_t>(loguy);
                    continue;
                }
            } else {
                if (loguy < shi) {
                    lostk[stkptr] = static_cast<std::size_t>(loguy);
                    histk[stkptr] = hi;
                    ++stkptr;
                }
                if (slo < higuy) {
                    hi = static_cast<std::size_t>(higuy);
                    continue;
                }
            }
        }

        // Pending parts on the stack.
        --stkptr;
        if (stkptr < 0)
            return;
        lo = lostk[stkptr];
        hi = histk[stkptr];
    }
}

// XArray::BubbleSort, step for step: passes from the end towards it1, swapping
// neighbours that compare below zero; stops after a pass without a swap.
template <typename T, typename Compare>
void bubble_sort(std::vector<T>& a, Compare compare) {
    if (a.size() <= 1)
        return;
    bool noswap = true;
    for (std::size_t it1 = 1; it1 < a.size(); ++it1) {
        for (std::size_t it2 = a.size() - 1; it2 >= it1; --it2) {
            if (compare(a[it2], a[it2 - 1]) < 0) {
                std::swap(a[it2], a[it2 - 1]);
                noswap = false;
            }
        }
        if (noswap)
            break;
        noswap = true;
    }
}

// The values of the build option RECK2_SORT. Adding a value means adding one
// row here (and its name to RECK2_SORT_VALUES in CMakeLists.txt).
enum class SortAlgorithm : std::uint8_t { QuickSort, BubbleSort };

struct SortOption {
    std::string_view name;
    SortAlgorithm algorithm;
};

inline constexpr SortOption SortOptions[] = {
    // The original game's order: equal priorities swap on every sort.
    {"original", SortAlgorithm::QuickSort},
    // Equal keys keep the order they had before the sort. bubble_sort rather
    // than std::stable_sort: priority_sort wraps on extreme priorities, and only
    // a fixed algorithm gives every platform the same order for such a compare.
    {"stable", SortAlgorithm::BubbleSort},
};

namespace detail {

constexpr std::size_t sort_option_index(std::string_view name) {
    std::size_t i = 0;
    while (i < std::size(SortOptions) && SortOptions[i].name != name)
        ++i;
    return i;
}

#ifndef RECK2_SORT
#error "RECK2_SORT is not defined; the reck2 CMake target defines it"
#endif
// The only place that reads the build option.
inline constexpr std::size_t SelectedSort = sort_option_index(RECK2_SORT);
static_assert(SelectedSort < std::size(SortOptions), "RECK2_SORT names no row of SortOptions");

}  // namespace detail

// The sort for the places where CK sorts with XArray::Sort (its unstable
// quicksort), as chosen by RECK2_SORT.
template <typename T, typename Compare>
void ck_qsort(std::vector<T>& a, Compare compare) {
    constexpr SortAlgorithm algorithm = SortOptions[detail::SelectedSort].algorithm;
    if constexpr (algorithm == SortAlgorithm::QuickSort)
        quick_sort(a, compare);
    else
        bubble_sort(a, compare);
}

// The name of the RECK2_SORT value this library was built with.
constexpr std::string_view sort_option_name() {
    return SortOptions[detail::SelectedSort].name;
}

}  // namespace reck2::program
