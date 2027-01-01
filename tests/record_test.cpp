#include "reck2/own/record.hpp"

#include <cstring>

#include "reck2/state/memory.hpp"
#include "test.hpp"

using namespace reck2::own;

int main() {
    reck2::test::Suite suite;
    reck2::state::Heap heap(reck2::state::Area::Changing);

    suite.run("a new record: every port closed, every link one frame away, no child on", [&heap](reck2::test::Suite& t) {
        const NodeShape shape{2, 3, 2, 1};
        const std::size_t words = NodeRecord::bytes(shape) / 4;
        const auto* const memory = static_cast<const std::uint32_t*>(heap.add(words * 4));
        const NodeRecord* const r = init_record(memory, shape);
        RECK2_CHECK(t, words == 6 + 2 + 3 + 2 + 1 + 4);  // 1: the masks are whole 64-bit words
        RECK2_CHECK(t, r->flags == 0 && r->shape == shape);
        for (int i = 0; i < 5; ++i)
            RECK2_CHECK(t, r->inputs()[i] == 0);
        for (int i = 0; i < 2; ++i)
            RECK2_CHECK(t, r->countdowns()[i].left == 1 && r->countdowns()[i].waiting == 0);
        RECK2_CHECK(t, r->masks()->active == 0 && r->masks()->waiting == 0 && memory[13] == 0);
        RECK2_CHECK(t, reinterpret_cast<const std::uint32_t*>(r->masks() + 1) == memory + words);
    });

    suite.run("the parts lie side by side, and a copy of the bytes is the record", [&heap](reck2::test::Suite& t) {
        const NodeShape shape{1, 2, 1, 0};
        const std::size_t words = NodeRecord::bytes(shape) / 4;
        const NodeRecord* const from = init_record(heap.add(words * 4), shape);
        reck2::state::write(&from->flags, reck2::program::behavior_flags::Active);
        reck2::state::write(from->inputs(), PortActive);
        reck2::state::write(from->outputs() + 1, PortActive);
        reck2::state::write(from->countdowns(), {7, 1});
        const auto* const block = static_cast<const std::uint32_t*>(heap.add(400));
        reck2::state::write(block + 30, from, NodeRecord::bytes(shape));
        const auto* const to = reinterpret_cast<const NodeRecord*>(block + 30);
        RECK2_CHECK(t, to->flags == reck2::program::behavior_flags::Active);
        RECK2_CHECK(t, to->inputs()[0] == PortActive);
        RECK2_CHECK(t, to->outputs()[0] == 0 && to->outputs()[1] == PortActive);
        RECK2_CHECK(t, to->countdowns()[0].left == 7 && to->countdowns()[0].waiting == 1);
        RECK2_CHECK(t, reinterpret_cast<const std::uint32_t*>(to->countdowns() + 1) == block + 30 + words);
    });

    return suite.finish();
}
