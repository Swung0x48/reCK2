// The block of script state (reck2/image/script_image.hpp): layouts, comparing, files. Reading and writing CK's objects
// is checked in the engine (docs/measurements/script-image.md).

#include "reck2/image/script_image.hpp"

#include <vector>

#include "test.hpp"

using namespace reck2::image;
using Bytes = std::vector<std::uint8_t>;

namespace {

// Script 10 with a behavior, its waiting links and two values, the second only for the picture; script 20 with one
// value of `room` bytes; the value 5 without a script.
std::shared_ptr<const Layout> make_layout(std::uint64_t identity, std::size_t room) {
    auto l = std::make_shared<Layout>();
    l->begin(0, 0);
    l->add(ItemKind::Value, 5, 4);
    l->begin(10, identity);
    l->add(ItemKind::Behavior, 10, 8);
    l->add(ItemKind::Delayed, 10, 16);
    l->add(ItemKind::Value, 11, 3);
    l->add(ItemKind::Value, 12, 4, true);
    l->begin(20, 7);
    l->add(ItemKind::Value, 21, room);
    return l;
}

Saved make_saved(std::shared_ptr<const Layout> layout) {
    Saved s{layout, Bytes(layout->bytes())};
    std::uint8_t next = 1;
    for (const Item& i : layout->items()) {
        put_value(i, s.block, Bytes{next, 2, 3});
        ++next;
    }
    return s;
}

void set(Saved& s, std::size_t item, const Bytes& v) { put_value(s.layout->items()[item], s.block, v); }

}  // namespace

int main() {
    reck2::test::Suite suite;

    suite.run("a shorter value leaves nothing of the longer one", [](reck2::test::Suite& t) {
        Saved a = make_saved(make_layout(1, 8)), b = a;
        set(b, 5, {1, 2, 3, 4, 5, 6, 7, 8});
        RECK2_CHECK(t, first_difference(a, b)->object == 21);
        set(b, 5, {6, 2, 3});
        RECK2_CHECK(t, a.block == b.block && !first_difference(a, b));
    });

    suite.run("the items that differ, and only they", [](reck2::test::Suite& t) {
        const Saved a = make_saved(make_layout(1, 8));
        Saved b = a;
        set(b, 0, {9}), set(b, 3, {4, 2, 4}), set(b, 5, {});
        std::vector<std::uint32_t> items;
        differing_items(*a.layout, a.block, b.block, items);
        RECK2_CHECK(t, (items == std::vector<std::uint32_t>{0, 3, 5}));
    });

    suite.run("what is only for the picture can be left out", [](reck2::test::Suite& t) {
        const Saved a = make_saved(make_layout(1, 8));
        Saved b = a;
        set(b, 4, {0});
        RECK2_CHECK(t, first_difference(a, b)->object == 12);
        RECK2_CHECK(t, !first_difference(a, b, Compare::WithoutDisplay));
    });

    suite.run("copies with other room compare by their values", [](reck2::test::Suite& t) {
        const Saved a = make_saved(make_layout(1, 4));
        Saved b = make_saved(make_layout(1, 32));
        RECK2_CHECK(t, !first_difference(a, b));
        set(b, 5, {6, 2, 4});
        RECK2_CHECK(t, first_difference(a, b)->object == 21);
    });

    suite.run("another structure is named, another set of values without a script is not", [](reck2::test::Suite& t) {
        const auto l = make_layout(1, 4);
        RECK2_CHECK(t, !changed_root(*l, *make_layout(1, 32)));
        RECK2_CHECK(t, changed_root(*l, *make_layout(2, 4)) == 10u);
        Layout less;
        less.begin(10, 1);
        RECK2_CHECK(t, changed_root(*l, less) == 20u && changed_root(less, *l) == 20u);
        less.begin(20, 7);
        RECK2_CHECK(t, !changed_root(*l, less));
    });

    suite.run("a layout reads back; damaged ones do not", [](reck2::test::Suite& t) {
        const auto l = make_layout(1, 8);
        Bytes file;
        l->write(file);
        const auto back = Layout::read(file);
        RECK2_CHECK(t, back && *back == *l);
        for (std::size_t cut = 0; cut < file.size(); ++cut) {
            RECK2_CHECK(t, !Layout::read(std::span(file).first(cut)));
        }
        Bytes moved = file;
        moved[4 + 3 * 16 + 4 + 16 + 4] ^= 8;  // the second item's offset
        RECK2_CHECK(t, !Layout::read(moved));
    });

    return suite.finish();
}
