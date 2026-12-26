// The player's own start from a file (--write-start, --start-from): the snapshot of the whole engine at the point where the
// game waits for a level, with what the host has beside it, and the names of the functions that the host gave to blocks.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>

#include "full_snapshot.hpp"

namespace bmmo::sim {
class headless_engine;
}

namespace snapshot {

// Everything set before that point that the result depends on.
struct StartSettings {
    std::filesystem::path root;   // of the game
    std::string needs;            // host_needs::text
    std::string settings;         // the others, "name value" in lines
};

// The host's own numbers.
struct StartState {
    std::uint32_t rand = 0;   // the game's rand()
};

// Both say why not; empty: done.
std::string write_start(bmmo::sim::headless_engine &engine, const StartSettings &settings, const StartState &state,
                        const std::filesystem::path &to);

struct FileBytes {
    std::unique_ptr<std::uint8_t[]> at;
    std::size_t size = 0;   // 0 too if there is no such file

    std::span<const std::uint8_t> bytes() const { return {at.get(), size}; }
};

// First whether the file can be used here at all: the engine is not touched.
class StartFile {
public:
    std::string open(const std::filesystem::path &file, const StartSettings &settings);
    // The engine has its managers and nothing loaded. Once refused it is thrown away.
    std::string start(bmmo::sim::headless_engine &engine, StartState &state);

private:
    FileBytes bytes_;
    FullView file_;   // of these
    StartSettings settings_;
};

}  // namespace snapshot
