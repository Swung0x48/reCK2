#include "reck2/own/record.hpp"

#include <cstring>
#include <vector>

#include "test.hpp"

using namespace reck2::own;

int main() {
    reck2::test::Suite suite;

    suite.run("a new record: every port closed, every link one frame away", [](reck2::test::Suite& t) {
        const NodeShape shape{2, 3, 2};
        std::vector<std::uint32_t> memory(NodeRecord::bytes(shape) / 4, 0xCDCDCDCDu);
        NodeRecord* const r = init_record(memory.data(), shape);
        RECK2_CHECK(t, memory.size() == 4 + 2 + 3 + 2);
        RECK2_CHECK(t, r->flags == 0 && r->shape == shape);
        for (int i = 0; i < 5; ++i)
            RECK2_CHECK(t, r->inputs()[i] == 0);
        for (int i = 0; i < 2; ++i)
            RECK2_CHECK(t, r->countdowns()[i].left == 1 && r->countdowns()[i].waiting == 0);
    });

    suite.run("the parts lie side by side, and a copy of the bytes is the record", [](reck2::test::Suite& t) {
        const NodeShape shape{1, 2, 1};
        std::vector<std::uint32_t> loose(NodeRecord::bytes(shape) / 4), block(100);
        NodeRecord* const from = init_record(loose.data(), shape);
        from->flags = reck2::program::behavior_flags::Active;
        from->inputs()[0] = PortActive;
        from->outputs()[1] = PortActive;
        from->countdowns()[0] = {7, 1};
        std::memcpy(block.data() + 31, loose.data(), NodeRecord::bytes(shape));
        auto* const to = reinterpret_cast<NodeRecord*>(block.data() + 31);
        RECK2_CHECK(t, to->flags == reck2::program::behavior_flags::Active);
        RECK2_CHECK(t, to->inputs()[0] == PortActive);
        RECK2_CHECK(t, to->outputs()[0] == 0 && to->outputs()[1] == PortActive);
        RECK2_CHECK(t, to->countdowns()[0].left == 7 && to->countdowns()[0].waiting == 1);
        RECK2_CHECK(t, reinterpret_cast<std::uint32_t*>(to->countdowns() + 1) == block.data() + 31 + loose.size());
    });

    return suite.finish();
}
