// A pair of 32-bit numbers in one register, of which the lower one is an index.
#include <cstdint>
#include <cstdio>
#include <vector>

struct At {
    std::uint32_t graph = 0xffffffff;
    std::uint32_t child = 0xffffffff;
};
struct Child {
    std::uint32_t behavior, procedure, more[3];
};
struct Body {
    std::vector<Child> children;
};
inline At child_with(const std::vector<Body>& bodies, std::uint32_t Child::* what, std::uint32_t is) {
    for (std::uint32_t g = 0; g < bodies.size(); ++g)
        for (std::uint32_t c = 0; c < bodies[g].children.size(); ++c)
            if (bodies[g].children[c].*what == is)
                return {g, c};
    return {};
}
__declspec(noinline) void visit(std::uint32_t graph, std::uint32_t queue, const Body& body) {
    std::printf("graph %u queue %u of %zu\n", graph, queue, body.children.size());
    std::fflush(stdout);
}
__declspec(noinline) void walk(const std::vector<Body>& bodies, const std::vector<std::uint32_t>& queues, std::uint32_t graph,
                               std::uint32_t at, std::vector<std::uint32_t>& ran) {
    At running = child_with(bodies, &Child::behavior, at);
    for (;;) {
        visit(graph, queues[graph], bodies[graph]);
        if (running.graph == graph)
            ran[graph] = bodies[graph].children[running.child].behavior;
        if (graph == 0)
            return;
        running = child_with(bodies, &Child::procedure, graph);
        graph = running.graph;
    }
}
int main() {
    const std::uint32_t none = 0xffffffff;
    const std::vector<Body> bodies = {{{{1, none, {}}, {2, 1, {}}}}, {{{3, none, {}}, {4, none, {}}}}};
    std::vector<std::uint32_t> ran(2);
    walk(bodies, {240, 336}, 1, 3, ran);
    std::printf("ran %u %u\n", ran[0], ran[1]);
}
