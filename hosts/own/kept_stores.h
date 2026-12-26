// What this host keeps in a folder for later runs, each kind in a pack of its own (kept_pack.h): the game's files unpacked,
// and collision surfaces. Neither changes a result: what is damaged or made of something else counts as missing, and is
// made again.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "CKAll.h"
#include "PhysicsHullStore.h"
#include "kept_pack.h"

namespace kept {

// For CKPathManager::SetUnpackedFiles. A kept file is used while the file it was made of has the same path, size and time
// of change; when only the time differs, if a checksum over all of the file is the same.
class Files final : public CKUnpackedFiles {
public:
    explicit Files(const std::filesystem::path &folder);
    char *Load(CKSTRING filename, int &size) override;
    void Keep(CKSTRING filename, const char *file, int file_size, const char *form, int form_size) override;
    void write() { written += pack_.write(); }

    // For the host's report: files taken from the pack, files unpacked, blocks written, blocks that could not be used.
    int taken = 0, unpacked = 0, written = 0, refused = 0;

private:
    // The first part of a block; the path follows it.
    struct Source {
        std::uint64_t size;
        std::int64_t changed;
        std::uint64_t checksum;   // only in a block
    };
    bool look_up(CKSTRING filename);

    Pack pack_;
    Source source_{};      // of the file Load was last asked for, as the folder says; Keep is about the same one
    std::string path_;     // the same; empty: there is no such file
};

// For CKIpionManager::SetHullStore: a surface under all that it was computed from (PhysicsSurfaceMemo::Inputs), which is
// compared byte for byte. `build` names the physics; each has a pack of its own. It stands for the pinned sources, the
// patches and the recipe, not for the compiler or for sources edited in place: use an empty folder after such a change.
class Hulls final : public PhysicsHullStore {
public:
    // keeps: surfaces built are put into the folder; else it is only read.
    Hulls(const std::filesystem::path &folder, std::string_view build, bool keeps);
    IVP_Compact_Surface *Load(const std::vector<unsigned char> &inputs) override;
    void Save(const std::vector<unsigned char> &inputs, const IVP_Compact_Surface *surface) override;
    void write() { written += pack_.write(); }

    // As Files.
    int taken = 0, built = 0, written = 0, refused = 0;

private:
    Pack pack_;
    bool keeps_;
    std::vector<unsigned char> kept_inputs_;   // Load's, kept for its memory
};

}  // namespace kept
