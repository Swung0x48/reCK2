#include "host_needs.h"

#include <stdexcept>

host_needs::Options game_options(unsigned needs, const std::optional<std::vector<std::string>>& edits) {
    host_needs::Options options;
    options.needs = needs;
    if (!edits)
        return options;
    options.hotfixes = options.random = false;
    for (const auto& edit : *edits) {
        if (edit == "player-hotfixes")
            options.hotfixes = true;
        else if (edit == "explosion-random")
            options.random = true;
        else if (edit == "tas-legacy")
            options.legacy = true;
        else
            throw std::runtime_error("no edit is called " + edit);
    }
    return options;
}
