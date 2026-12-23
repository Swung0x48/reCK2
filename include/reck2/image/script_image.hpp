#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

// The run-time state of all scripts of a context as one block of bytes: values and object ids, no pointer. Where each
// object's state stands is the Layout, computed once per structure of the scripts and shared by every saved copy.
// Who reads and writes the objects themselves is the host (hosts/image for CK's own).
namespace reck2::image {

enum class ItemKind : std::uint8_t {
    Behavior,  // flags, last execution time, flags of the ports, delays and marks of the links in its graph
    Delayed,   // ids of the links waiting for their turn, in order; follows the graph's Behavior
    Value,     // the bytes of a local or output parameter
};

// One object's slot in the block: a word with the bytes in use, then `capacity` bytes, zero behind the used ones.
struct Item {
    std::uint32_t object = 0;    // its id
    std::uint32_t offset = 0;    // of the slot
    std::uint32_t capacity = 0;  // a multiple of 4
    ItemKind kind = ItemKind::Value;
    bool display_only = false;  // nothing but the picture or the sound depends on it
    std::uint16_t reserved = 0;

    bool operator==(const Item&) const = default;
};

// The slots of one root script, in a row. Root 0: values that belong to no script (cells of data arrays, globals).
struct Segment {
    std::uint32_t root = 0;
    std::uint32_t first_item = 0;
    std::uint64_t identity = 0;  // of the script's structure: equal ones have the same items and the same wiring

    bool operator==(const Segment&) const = default;
};

class Layout {
public:
    // Starts the segment the following items go to. Roots come in ascending order.
    void begin(std::uint32_t root, std::uint64_t identity);
    void add(ItemKind kind, std::uint32_t object, std::size_t capacity, bool display_only = false);

    [[nodiscard]] const std::vector<Segment>& segments() const { return segments_; }
    [[nodiscard]] const std::vector<Item>& items() const { return items_; }
    // One past the last item of a segment.
    [[nodiscard]] std::size_t end_item(std::size_t segment) const;
    [[nodiscard]] std::size_t segment_of(std::size_t item) const;
    [[nodiscard]] std::size_t bytes() const { return bytes_; }

    void write(std::vector<std::uint8_t>& out) const;
    // Null when the bytes are not a layout.
    static std::shared_ptr<const Layout> read(std::span<const std::uint8_t> in);

    bool operator==(const Layout&) const = default;

private:
    std::vector<Segment> segments_;
    std::vector<Item> items_;
    std::size_t bytes_ = 0;
};

// The used bytes of a slot, and putting them there (they fit).
[[nodiscard]] std::span<const std::uint8_t> value(const Item& item, std::span<const std::uint8_t> block);
void put_value(const Item& item, std::span<std::uint8_t> block, std::span<const std::uint8_t> value);

// A saved copy.
struct Saved {
    std::shared_ptr<const Layout> layout;
    std::vector<std::uint8_t> block;
};

// The first script whose structure is not the one it was saved with; nothing when all are.
[[nodiscard]] std::optional<std::uint32_t> changed_root(const Layout& saved, const Layout& live);

// The items whose bytes differ between two blocks of one layout, ascending.
void differing_items(const Layout& layout, std::span<const std::uint8_t> a, std::span<const std::uint8_t> b,
                     std::vector<std::uint32_t>& out);

enum class Compare { All, WithoutDisplay };

// The object whose state differs first, or is in one copy only; nothing when the copies are equal. Room left in the
// slots does not count, so copies made with different layouts compare too.
[[nodiscard]] std::optional<Item> first_difference(const Saved& a, const Saved& b, Compare what = Compare::All);

}  // namespace reck2::image
