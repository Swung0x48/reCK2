#include "reck2/image/script_image.hpp"

#include <algorithm>
#include <cstring>

namespace reck2::image {
namespace {

constexpr std::size_t kSizeWord = 4;

template <class T>
void append(std::vector<std::uint8_t>& out, const std::vector<T>& values) {
    const auto count = static_cast<std::uint32_t>(values.size());
    const std::size_t at = out.size();
    out.resize(at + sizeof(count) + count * sizeof(T));
    std::memcpy(out.data() + at, &count, sizeof(count));
    if (count != 0) {
        std::memcpy(out.data() + at + sizeof(count), values.data(), count * sizeof(T));
    }
}

template <class T>
bool take(std::span<const std::uint8_t>& in, std::vector<T>& values) {
    std::uint32_t count = 0;
    if (in.size() < sizeof(count)) {
        return false;
    }
    std::memcpy(&count, in.data(), sizeof(count));
    in = in.subspan(sizeof(count));
    if (in.size() / sizeof(T) < count) {
        return false;
    }
    values.resize(count);
    if (count != 0) {
        std::memcpy(values.data(), in.data(), count * sizeof(T));
    }
    in = in.subspan(count * sizeof(T));
    return true;
}

}  // namespace

void Layout::begin(std::uint32_t root, std::uint64_t identity) {
    segments_.push_back({root, static_cast<std::uint32_t>(items_.size()), identity});
}

void Layout::add(ItemKind kind, std::uint32_t object, std::size_t capacity, bool display_only) {
    const auto rounded = static_cast<std::uint32_t>((capacity + 3) & ~std::size_t{3});
    items_.push_back({object, static_cast<std::uint32_t>(bytes_), rounded, kind, display_only});
    bytes_ += kSizeWord + rounded;
}

std::size_t Layout::end_item(std::size_t segment) const {
    return segment + 1 < segments_.size() ? segments_[segment + 1].first_item : items_.size();
}

std::size_t Layout::segment_of(std::size_t item) const {
    const auto after = std::upper_bound(segments_.begin(), segments_.end(), item,
                                        [](std::size_t i, const Segment& s) { return i < s.first_item; });
    return static_cast<std::size_t>(after - segments_.begin()) - 1;
}

void Layout::write(std::vector<std::uint8_t>& out) const {
    append(out, segments_);
    append(out, items_);
}

std::shared_ptr<const Layout> Layout::read(std::span<const std::uint8_t> in) {
    std::vector<Segment> segments;
    std::vector<Item> items;
    if (!take(in, segments) || !take(in, items) || !in.empty()) {
        return nullptr;
    }
    // Built again from what was read: a file cannot place a slot outside the block or over another.
    auto layout = std::make_shared<Layout>();
    std::size_t item = 0;
    for (std::size_t s = 0; s < segments.size(); ++s) {
        const std::size_t end = s + 1 < segments.size() ? segments[s + 1].first_item : items.size();
        if (segments[s].first_item != item || end < item || end > items.size() ||
            (s > 0 && segments[s].root <= segments[s - 1].root)) {
            return nullptr;
        }
        layout->begin(segments[s].root, segments[s].identity);
        for (; item < end; ++item) {
            if (items[item].kind > ItemKind::Value) {
                return nullptr;
            }
            layout->add(items[item].kind, items[item].object, items[item].capacity, items[item].display_only);
        }
    }
    return layout->items_ == items ? layout : nullptr;
}

std::span<const std::uint8_t> value(const Item& item, std::span<const std::uint8_t> block) {
    std::uint32_t used = 0;
    std::memcpy(&used, block.data() + item.offset, kSizeWord);
    return block.subspan(item.offset + kSizeWord, std::min(used, item.capacity));
}

void put_value(const Item& item, std::span<std::uint8_t> block, std::span<const std::uint8_t> value) {
    const auto used = static_cast<std::uint32_t>(value.size());
    std::uint8_t* slot = block.data() + item.offset;
    std::memcpy(slot, &used, kSizeWord);
    if (used != 0) {
        std::memcpy(slot + kSizeWord, value.data(), used);
    }
    std::memset(slot + kSizeWord + used, 0, item.capacity - used);
}

std::optional<std::uint32_t> changed_root(const Layout& saved, const Layout& live) {
    auto a = saved.segments().begin(), a_end = saved.segments().end();
    auto b = live.segments().begin(), b_end = live.segments().end();
    // The values without a script have no structure: the host's object table says which of them exist.
    if (a != a_end && a->root == 0) ++a;
    if (b != b_end && b->root == 0) ++b;
    for (; a != a_end && b != b_end; ++a, ++b) {
        if (a->root != b->root || a->identity != b->identity) {
            return std::min(a->root, b->root);
        }
    }
    if (a != a_end) return a->root;
    if (b != b_end) return b->root;
    return std::nullopt;
}

void differing_items(const Layout& layout, std::span<const std::uint8_t> a, std::span<const std::uint8_t> b,
                     std::vector<std::uint32_t>& out) {
    const std::vector<Item>& items = layout.items();
    for (std::size_t s = 0; s < layout.segments().size(); ++s) {
        const std::size_t first = layout.segments()[s].first_item, end = layout.end_item(s);
        if (first == end) {
            continue;
        }
        const std::size_t from = items[first].offset;
        const std::size_t to = end < items.size() ? items[end].offset : layout.bytes();
        if (std::memcmp(a.data() + from, b.data() + from, to - from) == 0) {
            continue;
        }
        for (std::size_t i = first; i < end; ++i) {
            if (std::memcmp(a.data() + items[i].offset, b.data() + items[i].offset, kSizeWord + items[i].capacity) != 0) {
                out.push_back(static_cast<std::uint32_t>(i));
            }
        }
    }
}

std::optional<Item> first_difference(const Saved& a, const Saved& b, Compare what) {
    const std::vector<Item>&x = a.layout->items(), &y = b.layout->items();
    const bool same_layout = a.layout == b.layout || *a.layout == *b.layout;
    if (same_layout && a.block == b.block) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < std::max(x.size(), y.size()); ++i) {
        if (i >= x.size() || i >= y.size()) {
            return i < x.size() ? x[i] : y[i];
        }
        if (x[i].object != y[i].object || x[i].kind != y[i].kind) {
            return x[i];
        }
        if (what == Compare::WithoutDisplay && x[i].display_only) {
            continue;
        }
        const auto p = value(x[i], a.block), q = value(y[i], b.block);
        if (!std::ranges::equal(p, q)) {
            return x[i];
        }
    }
    return std::nullopt;
}

}  // namespace reck2::image
