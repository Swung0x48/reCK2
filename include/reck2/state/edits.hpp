#pragma once

// Edits with their state rules (docs/spec/graph-bytecode.md sections 6 and
// 8.1; n1-handles.md H2). Each function is one CK method: the program edit of
// edit.hpp, then what the same method does to the state of entries that
// already exist, following Ballanced's CK2 (the comment of each function
// names the source). The entries an edit creates or frees get or lose their
// state at the next Store::sync, which the caller runs after every edit.
//
// A destroyed link that sits in a graph's delayed list stays there as a stale
// handle: CKBehaviorLink::PreDelete takes it out of its start IO's list and
// of the link list of that IO's owner, not out of m_Links, which keeps a
// dangling pointer (CKBehaviorLink.cpp). The scheduler drops the stale handle
// at that graph's next CheckBehaviorActivity and does nothing else with it.

#include <cstddef>

#include "reck2/program/ids.hpp"
#include "reck2/program/program.hpp"
#include "reck2/state/store.hpp"

namespace reck2::state {

// CKBehavior::AddSubBehaviorLink: on success the link's
// CKBL_OLD_IN_DELAYED_LIST is cleared, also when the graph lists it already.
bool add_sub_behavior_link(program::Module& m, Store& s, program::BehaviorId graph, program::LinkId link);

// CKBehavior::RemoveSubBehaviorLink(int) and (CKBehaviorLink*): the link
// leaves the graph's links and the first place it has in the graph's delayed
// list; it keeps CKBL_OLD_IN_DELAYED_LIST, which AddSubBehaviorLink clears
// when it comes back.
program::LinkId remove_sub_behavior_link(program::Module& m, Store& s, program::BehaviorId graph, std::size_t pos);
program::LinkId remove_sub_behavior_link(program::Module& m, Store& s, program::BehaviorId graph,
                                         program::LinkId link);

}  // namespace reck2::state
