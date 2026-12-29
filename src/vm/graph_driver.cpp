#include "reck2/vm/graph_driver.hpp"

namespace reck2::vm {

GraphDriver::GraphDriver(program::Module& m, interp::Interpreter& interp, lean::Cache& cache, lean::Options options)
    : m_(m), interp_(interp), nodes_(interp.store().nodes()), host_(m, nodes_, *this), driver_(host_, cache, options) {
    interp_.set_graph_executor(this);
    interp_.store().set_listener(this);
    m_.watch(*this);
}

GraphDriver::~GraphDriver() {
    reading({});
    interp_.set_graph_executor(nullptr);
    interp_.store().set_listener(nullptr);
    m_.unwatch(*this);
}

const lean::Instance<own::OwnHost>* GraphDriver::instance(program::BehaviorId graph) const {
    own::Node* const node = nodes_.find(graph);
    return node ? driver_.instance(*node) : nullptr;
}

std::int32_t GraphDriver::execute_graph(state::BehaviorRecord& graph) {
    return driver_.execute(*graph.node);
}

const void* GraphDriver::state_of(program::Ref entry) const {
    if (const void* const node = nodes_.find(m_.as_behavior(entry)))
        return node;
    if (const void* const port = nodes_.find(m_.as_io(entry)))
        return port;
    return nodes_.find(m_.as_link(entry));
}

void GraphDriver::touched(program::Ref entry, program::BehaviorId owner) {
    if (!driver_.called(owner))  // a block at its own ports, which is nearly always
        driver_.touched(state_of(entry), nodes_.find(owner));
}

void GraphDriver::reading(program::Ref entry) {
    driver_.reading(state_of(entry));
    if (entry)
        show_lists(m_.as_behavior(entry));
    else
        for (std::uint32_t i = 0; i < m_.entry_count(); ++i)
            show_lists(m_.as_behavior(m_.entry(i)));
}

// The store has a graph's two lists as CK has them; here they are the words of its links and the stack of its node.
void GraphDriver::show_lists(program::BehaviorId graph) {
    state::BehaviorRecord* const record = interp_.store().behavior(graph);
    const own::Node* const node = nodes_.find(graph);
    if (!record || !node)
        return;
    record->stack = node->stack;
    record->delayed.clear();
    host_.each_delayed(*node, [&](const own::Arc* link) { record->delayed.push_back(link->id); });
}

void GraphDriver::freed(program::Ref entry) {
    const auto gone = [this](const void* state) {
        if (state)
            driver_.changed(state);
    };
    gone(nodes_.find(program::BehaviorId{entry.index, entry.generation}));
    gone(nodes_.find(program::IoId{entry.index, entry.generation}));
    gone(nodes_.find(program::LinkId{entry.index, entry.generation}));
}

own::BlockCalls::Target GraphDriver::target(own::Node& block) {
    state::BehaviorRecord* const record = interp_.store().behavior(block.id);
    return {&block, record, record ? interp_.function_of(*record) : nullptr, nullptr};
}

void GraphDriver::call(const Target& block) {
    if (block.object)
        interp_.execute_block(*static_cast<state::BehaviorRecord*>(block.object),
                              *static_cast<const interp::KernelFn*>(block.function));
}

}  // namespace reck2::vm
