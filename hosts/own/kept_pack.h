// Blocks of bytes that engines on one machine keep for later runs, in one file with an index: a run that finds its blocks
// there opens one file. Any number of engines, in any number of processes, may use a pack at the same time.
//
// The file is a head, blocks, and the index the head points to. Nothing that is in use is ever moved or written over:
// who adds blocks writes them and a new index at the end, and the head last. So an engine that read an older index goes
// on with it, and one that is killed while it writes leaves the pack as it was. What a later block or index replaced stays
// as waste; the file can be deleted whenever no engine runs.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace kept {

// Not against a forger. Each step is one to one in the word taken in, so a change within one word never goes unnoticed.
std::uint64_t checksum(const void *data, std::size_t size, std::uint64_t seed = 0);

class Pack {
public:
    // A block has two parts, so that each can be read to where it is wanted.
    struct Entry {
        std::uint64_t key, offset, head, body, check;
    };

    // `format` names what the blocks are: a file with another counts as empty, and is written anew.
    Pack(std::filesystem::path file, std::string_view format);

    // The block under this key, or null.
    const Entry *find(std::uint64_t key) const;
    // Copies it to `head` and `body`, which have the room its entry says. False: it is damaged.
    bool read(const Entry &entry, void *head, void *body);

    // Adds a block, or replaces the one under its key; in the file it is after write().
    void put(std::uint64_t key, std::vector<char> head, std::vector<char> body);
    // Puts the added blocks into the file, less those that another engine put there meanwhile, and says how many it wrote.
    // A failure (a full disk, a folder that cannot be written) only means that a later run has to make them again.
    int write();

private:
    using Index = std::unordered_map<std::uint64_t, Entry>;
    struct Added {
        std::vector<char> head, body;
        std::uint64_t replaces;   // where the block lies that this one is for; 0: there was none
    };
    struct Head {
        char magic[8];
        std::uint64_t format, index, count, check;
    };
    struct Close {
        void operator()(std::FILE *file) const { std::fclose(file); }
    };
    using File = std::unique_ptr<std::FILE, Close>;   // null: it could not be opened

    // Unbuffered: every read and every write is of a whole part, and goes to the system as one.
    File open(const char *mode) const;
    // Where the next block goes: behind everything.
    std::uint64_t read_index(std::FILE *file, Index &index) const;

    std::filesystem::path path_;
    std::uint64_t format_;
    File file_;
    Index index_;
    std::unordered_map<std::uint64_t, Added> added_;
};

}  // namespace kept
