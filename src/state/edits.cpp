#include "reck2/state/edits.hpp"

#include "reck2/program/edit.hpp"

namespace reck2::state {

using program::Module;

bool add_sub_behavior_link(Module& m, Store& s, program::BehaviorId graph, program::LinkId link) {
    if (!program::add_sub_behavior_link(m, graph, link))
        return false;
    s.clear_in_delayed_list(link);
    return true;
}

program::LinkId remove_sub_behavior_link(Module& m, Store& s, program::BehaviorId graph, std::size_t pos) {
    const program::LinkId link = program::remove_sub_behavior_link(m, graph, pos);
    if (link)
        s.remove_delayed(graph, link);
    return link;
}

program::LinkId remove_sub_behavior_link(Module& m, Store& s, program::BehaviorId graph, program::LinkId link) {
    const program::LinkId removed = program::remove_sub_behavior_link(m, graph, link);
    if (removed)
        s.remove_delayed(graph, removed);
    return removed;
}

}  // namespace reck2::state
