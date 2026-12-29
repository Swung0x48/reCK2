// What BallanceMMO's engine changes of the game's scripts on the graph itself, as rows of the table of changes: the
// Player's hotfixes in "Default Level", BallanceMMO's own Random block in the scripts of the balls' explosions, and the
// edit of a replayed TAS. Whoever loads the game's files and runs the table has the scripts of the player.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "reck2/blocks/changes.hpp"

namespace bmmo::sim { class headless_engine; }

namespace script_edits {

// Whether they are wanted is said by these names (Changes::choose).
inline constexpr char HOTFIXES[] = "player-hotfixes";      // wanted unless something else is said
inline constexpr char RANDOM[] = "explosion-random";       // the same
inline constexpr char LEGACY[] = "tas-legacy";             // not wanted unless it is said

// `say` gets a line whenever one did something.
void add(reck2::blocks::Changes &changes, std::function<void(const std::string &line)> say);

// The engine keeps the table alive until the context is closed.
reck2::blocks::Changes &attach(bmmo::sim::headless_engine &engine);

// For checks: the edit after every file, and the engine's managers, look only at the objects made since the last one
// (CKNewObjects), which they find behind the older ones in the lists of the classes. A line for each list where one is not.
std::vector<std::string> lists_out_of_order(CKContext &context);

}  // namespace script_edits
