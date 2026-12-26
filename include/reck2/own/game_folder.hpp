#pragma once

// The game remembers in which folder it lies: in texts that begin with it. Bytes that leave the process have Word in its
// place, so that a game in another folder can take them.

#include <string>
#include <string_view>
#include <utility>

namespace reck2::own {

class GameFolder {
public:
    static constexpr std::string_view Word = "{game}";

    // Without a separator at its end. Empty: texts stay as they are.
    GameFolder(std::string folder = {}) : folder_(std::move(folder)) {}

    std::string written(const std::string& text) const { return swapped(text, folder_, Word); }
    std::string here(const std::string& text) const { return swapped(text, Word, folder_); }

private:
    std::string swapped(const std::string& text, std::string_view from, std::string_view to) const {
        if (folder_.empty() || !text.starts_with(from))
            return text;
        const std::string_view rest = std::string_view(text).substr(from.size());
        const bool whole = rest.empty() || rest.front() == '/' || rest.front() == '\\';
        return whole ? std::string(to).append(rest) : text;
    }

    std::string folder_;
};

}  // namespace reck2::own
