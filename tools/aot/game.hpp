#pragma once

// From the game's files to printed scripts (docs/spec/native-code.md section 4): the first half of the compiler. An engine
// loads the files as the player does and makes the same changes to their scripts (blocks::Changes), but plays no frame.

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "make.hpp"

namespace reck2::aot {

struct Game {
    std::filesystem::path root;  // the game's folder, with base.cmo and "3D Entities"
    std::filesystem::path out;   // where the libraries go, a folder in it for each set of needs
    std::vector<unsigned> needs;  // the sets, each complete (host_needs::complete)
    std::vector<std::filesystem::path> maps;  // files of levels that are not the game's
    std::optional<std::vector<std::string>> edits;  // those of script_edits.h that the host makes; without: what it makes
                                                    // unless something else is said
    bool counted = false;  // for a player that counts runs
};

// Prints every script of the game for each set of needs, into out/printed/<needs>, emptied before, and says on stdout how
// many. What is then to be compiled. Throws std::runtime_error if a file cannot be loaded or a change is refused that the
// player does not go on without. A script with a graph that cannot be printed is named, and is no error: no library can
// have it. It changes the working directory, as the player does.
std::vector<Making::Set> print_game(const Game& game);

}  // namespace reck2::aot
