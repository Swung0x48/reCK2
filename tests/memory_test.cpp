#include "reck2/state/by_id.hpp"
#include "reck2/state/copies.hpp"
#include "reck2/state/list.hpp"

#include <cstdint>
#include <random>
#include <algorithm>
#include <cstring>
#include <memory>
#include <new>
#include <vector>

#include "test.hpp"

using namespace reck2::state;

namespace {

const std::uint8_t* made(Heap& heap, std::size_t bytes, std::uint8_t with) {
    const auto* const at = static_cast<const std::uint8_t*>(heap.add(bytes));
    write(at, std::vector<std::uint8_t>(bytes, with).data(), bytes);
    return at;
}
bool holds(const std::uint8_t* at, std::size_t bytes, std::uint8_t what) {
    for (std::size_t i = 0; i < bytes; ++i)
        if (at[i] != what)
            return false;
    return true;
}
constexpr auto nobody = [](const std::byte*) {};

}  // namespace

int main() {
    reck2::test::Suite suite;

    suite.run("a thing that fits into a small block lies in one, aligned; what is freed serves the next of its size, all zero",
              [](reck2::test::Suite& t) {
                  Heap heap(Area::Changing);
                  bool whole = true, aligned = true;
                  for (std::size_t bytes = 1; bytes <= 300; ++bytes) {
                      const auto at = reinterpret_cast<std::uintptr_t>(heap.add(bytes));
                      whole = whole && (bytes > SmallBlock || at / SmallBlock == (at + bytes - 1) / SmallBlock);
                      aligned = aligned && at % (bytes >= 16 ? 16 : bytes > 8 ? 16 : bytes > 4 ? 8 : 4) == 0;
                  }
                  RECK2_CHECK(t, whole && aligned);
                  const std::uint8_t *const a = made(heap, 20, 1), *const b = made(heap, 20, 2);
                  heap.remove(a, 20);
                  heap.remove(b, 20);
                  RECK2_CHECK(t, b[19] == FreedByte && heap.add(18) == b && holds(b, 20, 0) && heap.add(20) == a);
              });

    suite.run("a copy put back brings the heap back: its bytes, and who has which place", [](reck2::test::Suite& t) {
        Heap heap(Area::Changing);
        Copies copies(heap, std::make_shared<Cells>());
        const std::uint8_t *const first = made(heap, 40, 1), *const long_one = made(heap, 5000, 2);
        copies.take(false);
        const Copy early = copies.last();

        heap.remove(first, 40);
        for (int i = 0; i < 30000; ++i)
            made(heap, 100, 3);  // some chunks
        const std::uint8_t* const large = made(heap, 3 * ChunkBytes, 4);
        copies.take(true);
        const Copy late = copies.last();
        RECK2_CHECK(t, !late.shares(early));

        copies.put_back(early, true, nobody);
        RECK2_CHECK(t, holds(first, 40, 1) && holds(long_one, 5000, 2));
        const std::uint8_t* const next = made(heap, 40, 5);
        RECK2_CHECK(t, next > long_one && next < long_one + 6000);  // cut from where the end was then
        RECK2_CHECK(t, made(heap, 3 * ChunkBytes, 6) == large);     // the chunk was never given back

        copies.put_back(late, true, nobody);
        RECK2_CHECK(t, holds(large, 3 * ChunkBytes, 4) && first[39] == FreedByte && made(heap, 40, 7) == first);
        copies.put_back(early, false, nobody);
        RECK2_CHECK(t, holds(first, 40, 1));
        std::uint8_t was = 0;
        late.read(heap, large, 2 * ChunkBytes, &was, 1);
        RECK2_CHECK(t, was == 4);
    });

    suite.run("a copy takes what was written through the door, and the rest can be asked for", [](reck2::test::Suite& t) {
        Heap heap(Area::Changing);
        Copies copies(heap, std::make_shared<Cells>());
        const std::uint8_t* const at = made(heap, 2000, 1);
        copies.take(false);
        const Copy before = copies.last();
        RECK2_CHECK(t, !copies.unmarked());
        write(at + 700, 2);
        RECK2_CHECK(t, !copies.unmarked());
        const_cast<std::uint8_t*>(at)[1500] = 3;
        RECK2_CHECK(t, copies.unmarked() == reinterpret_cast<const std::byte*>(at + 1500));
        copies.take(true);
        std::uint8_t seen[2] = {};
        copies.last().read(heap, at, 700, seen, 1);
        copies.last().read(heap, at, 1500, seen + 1, 1);
        RECK2_CHECK(t, seen[0] == 2 && seen[1] == 1);
        copies.take(false);
        copies.last().read(heap, at, 1500, seen + 1, 1);
        RECK2_CHECK(t, seen[1] == 3);
        copies.put_back(before, true, nobody);
        RECK2_CHECK(t, holds(at, 2000, 1));
    });

    suite.run("a heap that is put back to before its first use begins anew", [](reck2::test::Suite& t) {
        Heap heap(Area::Changing);
        Copies copies(heap, std::make_shared<Cells>());
        copies.take(false);
        const Copy empty = copies.last();
        const auto use = [&heap] {
            const std::uint8_t* const freed = made(heap, 40, 1);
            std::vector<const std::uint8_t*> places;
            for (const std::size_t bytes : {std::size_t{4}, std::size_t{40}, std::size_t{300}, ChunkBytes / 2, ChunkBytes / 2, 2 * ChunkBytes})
                places.push_back(made(heap, bytes, 2));
            heap.remove(freed, 40);
            return places;
        };
        const std::vector<const std::uint8_t*> places = use();
        copies.put_back(empty, true, nobody);
        RECK2_CHECK(t, heap.used() == 0);
        RECK2_CHECK(t, use() == places);
    });

    suite.run("a write of some bytes marks every small block it reaches, and one of none marks nothing",
              [](reck2::test::Suite& t) {
                  Heap heap(Area::Changing);
                  Copies copies(heap, std::make_shared<Cells>());
                  const std::uint8_t* const at = made(heap, 2000, 1);
                  const std::uint8_t* const edge = at + SmallBlock - reinterpret_cast<std::uintptr_t>(at) % SmallBlock;
                  const std::vector<std::uint8_t> two(8, 2);
                  copies.take(false);
                  write(edge - 4, two.data(), 8);
                  RECK2_CHECK(t, !copies.unmarked());
                  copies.take(false);
                  std::memcpy(lend(edge + SmallBlock - 1, 2), two.data(), 2);
                  RECK2_CHECK(t, !copies.unmarked());
                  copies.take(false);
                  write(edge, two.data(), 0);
                  lend(edge, 0);
                  *const_cast<std::uint8_t*>(edge) = 3;
                  RECK2_CHECK(t, copies.unmarked() == reinterpret_cast<const std::byte*>(edge));
              });

    suite.run("what is too large for a heap to count is refused", [](reck2::test::Suite& t) {
        Heap heap(Area::Changing);
        bool refused = false;
        try {
            heap.add(0xFFFF'FFFF);
        } catch (const std::bad_alloc&) {
            refused = true;
        }
        RECK2_CHECK(t, refused && heap.used() == 0);
    });

    suite.run("a copy of a chunk that somebody else put back to unused says so", [](reck2::test::Suite& t) {
        Heap heap(Area::Changing);
        const auto cells = std::make_shared<Cells>();
        Copies copies(heap, cells), other(heap, cells);
        made(heap, 40, 1);
        other.take(false);
        const Copy early = other.last();
        const std::size_t used = heap.used();
        made(heap, 2 * ChunkBytes, 2);
        copies.take(false);
        other.put_back(early, false, nobody);
        copies.take(false);
        const Copy again = copies.last();
        made(heap, 2 * ChunkBytes, 3);
        copies.put_back(again, false, nobody);
        RECK2_CHECK(t, heap.used() == used);
    });

    suite.run("a list and what there is by number mark every write, and come back with a copy", [](reck2::test::Suite& t) {
        Heap heap(Area::Changing);
        reck2::state::List<std::uint64_t> list(heap);
        reck2::state::ById<std::uint32_t> words(heap);
        std::vector<std::uint64_t> want;
        std::vector<std::uint32_t> want_words(5000);
        Copies copies(heap, std::make_shared<Cells>());
        copies.take(false);
        Copy kept = copies.last();
        auto kept_want = want;
        auto kept_words = want_words;
        std::minstd_rand random(1);
        bool same = true, marked = true;
        for (std::uint32_t step = 0; step < 4000; ++step) {
            const auto at = [&](std::size_t n) { return static_cast<int>(random() % n); };
            switch (random() % 8) {
            case 0: case 1: case 2: list.push_back(step), want.push_back(step); break;
            case 3: { const int i = at(want.size() + 1); list.insert(i, step), want.insert(want.begin() + i, step); break; }
            case 4: if (!want.empty()) { const int i = at(want.size()); list.erase(i), want.erase(want.begin() + i); } break;
            case 5: if (!want.empty()) { const int i = at(want.size()); list.set(i, step), want[static_cast<std::size_t>(i)] = step; } break;
            case 6: { const int i = at(want_words.size()); write(words.at(static_cast<std::uint32_t>(i)), step), want_words[static_cast<std::size_t>(i)] = step; break; }
            case 7: if (step % 97 == 0) { std::ranges::reverse(want); list.assign(want); } break;
            }
            if (step % 100 == 99) {
                marked = marked && !copies.unmarked();
                if (step % 300 == 99) {
                    copies.put_back(kept, true, nobody);
                    want = kept_want, want_words = kept_words;
                } else {
                    copies.take(true);
                    kept = copies.last(), kept_want = want, kept_words = want_words;
                }
                same = same && std::ranges::equal(list, want);
                for (std::uint32_t i = 0; i < want_words.size(); ++i)
                    same = same && (words.find(i) ? *words.find(i) : 0) == want_words[i];
            }
        }
        RECK2_CHECK(t, same && marked && want.size() > 100);
        while (static_cast<std::size_t>(list.size()) * sizeof(std::uint64_t) <= Heap::Most + 1000)  // its marks are found from its beginning alone
            list.push_back(1);
        copies.take(false);
        list.set(list.size() - 1, 2);
        RECK2_CHECK(t, !copies.unmarked());
        copies.put_back(copies.last(), true, nobody);
        RECK2_CHECK(t, list[list.size() - 1] == 1);
    });

    return suite.finish();
}
