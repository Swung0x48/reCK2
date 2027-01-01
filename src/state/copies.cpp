#include "reck2/state/copies.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <utility>

namespace reck2::state {

using Number = Cells::Number;

namespace {

constexpr std::size_t Blocks = ChunkBytes / SmallBlock;

// The small blocks of a segment that are in use and saved: [first, last).
struct Range {
    std::size_t first, last;
};
Range in_use(const Heap::Segment& s) {
    const std::size_t begin = s.number * ChunkBytes, used = s.chunk->used;
    if (used <= begin)
        return {0, 0};
    return {s.number == 0 ? FirstSaved : 0, std::min(Blocks, (used - begin + SmallBlock - 1) / SmallBlock)};
}

Number content_of(const Cells& cells, Number root, std::size_t block) {
    const Number node = root != 0 ? cells.node(root)[block / Cells::Width] : 0;
    return node != 0 ? cells.node(node)[block % Cells::Width] : 0;
}

}  // namespace

Number Cells::add() {
    Number n;
    if (!free_.empty()) {
        n = free_.back();
        free_.pop_back();
    } else {
        if (users_.size() == slabs_.size() * PerSlab) {
            free_.reserve(users_.size() + PerSlab);
            users_.reserve(users_.size() + PerSlab);
            slabs_.push_back(std::make_unique_for_overwrite<Slab>());
        }
        if (users_.empty())
            users_.push_back(1);  // number 0 is none
        n = static_cast<Number>(users_.size());
        users_.push_back(0);
    }
    users_[n] = 1;
    return n;
}

void Cells::drop(Number n, int level) {
    if (--users_[n] != 0)
        return;
    if (level != 0)
        for (std::size_t i = 0; i < Width; ++i)
            if (const Number below = node(n)[i]; below != 0)
                drop(below, level - 1);
    free_.push_back(n);
}

void Copy::clear() {
    for (const Number n : roots_)
        if (n != 0)
            cells_->drop(n, 2);
    roots_.clear();
}

void Copy::read(const Heap& heap, const void* at, std::size_t offset, void* to, std::size_t bytes) const {
    std::size_t place = reinterpret_cast<std::uintptr_t>(at) % ChunkBytes + offset;
    const std::size_t segment = heap.segment_of(at, offset);
    for (auto* out = static_cast<std::byte*>(to); bytes != 0;) {
        const std::size_t in = place % SmallBlock, n = std::min(SmallBlock - in, bytes);
        const std::size_t root = segment + place / ChunkBytes - (reinterpret_cast<std::uintptr_t>(at) % ChunkBytes + offset) / ChunkBytes;
        const Number content = root < roots_.size() ? content_of(*cells_, roots_[root], place % ChunkBytes / SmallBlock) : 0;
        if (content != 0)
            std::memcpy(out, cells_->at(content) + in, n);
        else
            std::memset(out, 0, n);
        out += n, place += n, bytes -= n;
    }
}

std::size_t Copy::bytes() const {
    std::size_t count = 0;
    for (const Number root : roots_)
        for (std::size_t i = 0; root != 0 && i < Cells::Width; ++i)
            if (const Number node = cells_->node(root)[i]; node != 0)
                count += Cells::Width - static_cast<std::size_t>(std::count(cells_->node(node), cells_->node(node) + Cells::Width, 0u));
    return count * SmallBlock;
}

// A node that only the last copy has is written in place, another one is made for it.
void Copies::set(Number& root, std::size_t block, Number content) {
    Cells& cells = *last_.cells_;
    const auto own = [&cells](Number& node, bool keeps) {
        if (node != 0 && cells.users(node) == 1)
            return;
        const Number made = cells.add();
        if (node == 0) {
            std::memset(cells.at(made), 0, SmallBlock);
        } else {
            std::memcpy(cells.at(made), cells.at(node), SmallBlock);
            for (std::size_t i = 0; keeps && i < Cells::Width; ++i)
                if (const Number below = cells.node(made)[i]; below != 0)
                    cells.use(below);
            cells.drop(node, 0);  // it has other users
        }
        node = made;
    };
    own(root, true);
    Number node = cells.node(root)[block / Cells::Width];
    own(node, true);
    cells.node(root)[block / Cells::Width] = node;
    Number& place = cells.node(node)[block % Cells::Width];
    if (const Number was = std::exchange(place, content); was != 0)
        cells.drop(was, 0);
}

template <typename F>
void Copies::each_marked(const Heap::Segment& s, const F& f) const {
    const Marks& marks = s.chunk->marks;
    if (s.number != 0) {
        if (marks.rest)
            for (std::size_t b = 0; b < Blocks; ++b)
                f(b);
        return;
    }
    for (std::size_t w = 0; w < std::size(marks.words); ++w)
        for (std::uint32_t bits = marks.words[w]; bits != 0; bits &= bits - 1)
            f(w * MarkWord + static_cast<std::size_t>(std::countr_zero(bits)));
}

void Copies::clear_marks() {
    for (const Heap::Segment& s : heap_.segments())
        if (s.number == 0)
            s.chunk->marks = {};
}

void Copies::take(bool known) {
    Cells& cells = *last_.cells_;
    last_.roots_.resize(heap_.segments().size());
    for (std::size_t n = 0; n < heap_.segments().size(); ++n) {
        const Heap::Segment& s = heap_.segments()[n];
        const Range use = in_use(s);
        Number& root = last_.roots_[n];
        if (use.first == use.last) {  // find() and write() go by the root
            if (const Number was = std::exchange(root, 0); was != 0)
                cells.drop(was, 2);
            continue;
        }
        const auto look = [&](std::size_t block) {
            const std::byte* const now = s.bytes() + block * SmallBlock;
            const bool saved = block >= use.first && block < use.last;
            const Number was = content_of(cells, root, block);
            if (!saved) {
                if (was != 0)
                    set(root, block, 0);
            } else if (was == 0 || std::memcmp(cells.at(was), now, SmallBlock) != 0) {
                const Number made = cells.add();
                std::memcpy(cells.at(made), now, SmallBlock);
                set(root, block, made);
            }
        };
        if (known)
            each_marked(s, look);
        else
            for (std::size_t block = 0; block < Blocks; ++block)
                look(block);
    }
    clear_marks();
}

void Copies::find(const Copy& from, bool known) {
    const Cells& cells = *last_.cells_;
    const std::vector<Heap::Segment>& segments = heap_.segments();
    for (std::size_t n = 0; n < segments.size(); ++n) {
        const Heap::Segment& s = segments[n];
        const Number root = n < from.roots_.size() ? from.roots_[n] : 0;
        const Number was = n < last_.roots_.size() ? last_.roots_[n] : 0;
        if (root == 0)
            continue;  // write() says that nobody uses it
        const auto add = [&](std::size_t block, Number content) {
            if (content != 0)
                ways_.push_back({s.bytes() + block * SmallBlock, content});
        };
        if (root != was || !known) {
            const Number *const all = cells.node(root), *const old = known && was != 0 ? cells.node(was) : nullptr;
            for (std::size_t i = 0; i < Cells::Width; ++i) {
                if (all[i] == 0 || (old && old[i] == all[i]))
                    continue;
                const Number *const contents = cells.node(all[i]), *const last = old && old[i] != 0 ? cells.node(old[i]) : nullptr;
                for (std::size_t b = 0; b < Cells::Width; ++b)
                    if (!last || last[b] != contents[b])
                        add(i * Cells::Width + b, contents[b]);
            }
        }
        if (known)
            each_marked(s, [&](std::size_t block) { add(block, content_of(cells, root, block)); });
    }
}

void Copies::write(const Copy& from) {
    const Cells& cells = *last_.cells_;
    for (const Way& w : ways_)
        std::memcpy(w.to, cells.at(w.content), SmallBlock);
    for (std::size_t n = 0; n < heap_.segments().size(); ++n)
        if (const Heap::Segment& s = heap_.segments()[n]; s.number == 0 && (n >= from.roots_.size() || from.roots_[n] == 0))
            s.chunk->used = 0;
    last_ = from;
    clear_marks();
}

const std::byte* Copies::unmarked() const {
    const Cells& cells = *last_.cells_;
    for (std::size_t n = 0; n < heap_.segments().size(); ++n) {
        const Heap::Segment& s = heap_.segments()[n];
        std::vector<bool> marked(Blocks);
        each_marked(s, [&](std::size_t block) { marked[block] = true; });
        const Range use = in_use(s);
        for (std::size_t block = use.first; block < use.last; ++block) {
            const std::byte* const now = s.bytes() + block * SmallBlock;
            const Number was = n < last_.roots_.size() ? content_of(cells, last_.roots_[n], block) : 0;
            if (marked[block])
                continue;
            if (was == 0)
                return now;
            if (const auto [a, b] = std::mismatch(now, now + SmallBlock, cells.at(was)); a != now + SmallBlock)
                return a;
        }
    }
    return nullptr;
}

}  // namespace reck2::state
