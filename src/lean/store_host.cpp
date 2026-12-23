#include "reck2/lean/store_host.hpp"

namespace reck2::lean {

Source::Function StoreGraph::function(const Behavior& b) const {
    if (b.function.host != 0)
        return {{}, 0, b.function.host};
    const program::Prototype* p = m_.prototype(b.function.prototype);
    return p ? Source::Function{p->guid, p->version, 0} : Source::Function{};
}

StoreReading read(const program::Module& m, state::BehaviorRecord& graph,
                  std::span<state::BehaviorRecord* const> queued, Options options) {
    StoreGraph host(m);
    return Reader<StoreGraph>::read(host, graph, queued, options);
}

std::vector<StoreHost::Behavior*> StoreHost::queued(const Behavior& graph) {
    std::vector<Behavior*> list;
    for (const Id b : graph.stack)
        list.push_back(find(b));
    return list;
}

StoreDriver::StoreDriver(interp::Interpreter& interp, Cache& cache, Options options)
    : interp_(interp), host_(interp), driver_(host_, cache, options) {
    interp_.set_graph_executor(this);
    interp_.store().set_listener(this);
}

StoreDriver::~StoreDriver() {
    interp_.set_graph_executor(nullptr);
    interp_.store().set_listener(nullptr);
}

std::int32_t StoreDriver::execute_graph(state::BehaviorRecord& graph) {
    if (check_ && !driver_.executing()) {  // the store follows the module already: a sync finds nothing to do
        in_store_check_ = true;
        interp_.store().sync(interp_.module());
        in_store_check_ = false;
    }
    return driver_.execute(graph);
}

void StoreDriver::changed(std::span<const void* const> records) {
    if (in_store_check_)
        driver_.disagree();
    for (const void* record : records)
        driver_.changed(record);
}

void StoreDriver::set_check(bool on) {
    check_ = on;
    driver_.set_check(on ? 1 : 0);
}

}  // namespace reck2::lean
