#include "reck2/lean/store_host.hpp"

#include <algorithm>

#include "reck2/lean/signature.hpp"

namespace reck2::lean {

Source::Function StoreGraph::function(const Behavior& b) const {
    if (b.function.host != 0) {
        const char* const name = functions_ ? functions_->host_name(b.function.host) : nullptr;
        const BlockRow* const row = signature_of(m_, b.id, name);
        return row ? Source::Function{row->guid, row->version, name, 0} : Source::Function{{}, 0, {}, b.function.host};
    }
    const program::Prototype* p = m_.prototype(b.function.prototype);
    return p ? Source::Function{p->guid, p->version, {}, 0} : Source::Function{};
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

// The list may still hold a link that an edit moved to another graph while it
// counts down: news to the instances that have it and the behaviour it opens.
void StoreHost::walk_delayed(Behavior& graph) {
    const state::Store& store = interp_.store();
    each_delayed(graph, [&](const Link* l) {
        if (!l || std::find(graph.links.begin(), graph.links.end(), l) != graph.links.end())
            return;
        store.touch(l, nullptr);
        if (l->end && l->end->owner)
            store.touch(l->end->owner, nullptr);
    });
    interp_.walk_delayed(graph);
}

StoreDriver::StoreDriver(interp::Interpreter& interp, Cache& cache, Options options)
    : interp_(interp), host_(interp), driver_(host_, cache, options) {
    interp_.set_graph_executor(this);
    interp_.store().set_listener(this);
}

StoreDriver::~StoreDriver() {
    interp_.set_graph_executor(nullptr);
    driver_.reading(nullptr);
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

void StoreDriver::reading(const void* record) {
    if (!in_store_check_)
        driver_.reading(record);
}

const Instance<StoreHost>* StoreDriver::instance(program::BehaviorId graph) const {
    state::BehaviorRecord* const b = host_.find(graph);
    return b ? driver_.instance(*b) : nullptr;
}

void StoreDriver::set_check(bool on) {
    check_ = on;
    driver_.set_check(on ? 1 : 0);
}

}  // namespace reck2::lean
