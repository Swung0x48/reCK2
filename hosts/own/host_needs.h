// AOT command-line selection for the host's game recipe.
#pragma once

#include "game_scripts.hpp"

host_needs::Options game_options(unsigned needs, const std::optional<std::vector<std::string>>& edits);
