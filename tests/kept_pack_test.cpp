// The file that engines keep blocks in for later runs (hosts/own/kept_pack.h).

#include "../hosts/own/kept_pack.h"

#include <array>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "test.hpp"

namespace {

namespace fs = std::filesystem;

std::vector<char> bytes(std::string_view text) { return {text.begin(), text.end()}; }

// The two parts of the block under a key, with a bar between; "none", or "damaged".
std::string block(kept::Pack& pack, std::uint64_t key) {
    const kept::Pack::Entry* const entry = pack.find(key);
    if (!entry)
        return "none";
    std::string head(static_cast<std::size_t>(entry->head), '\0'), body(static_cast<std::size_t>(entry->body), '\0');
    return pack.read(*entry, head.data(), body.data()) ? head + '|' + body : "damaged";
}

void flip(const fs::path& file, std::string_view text) {
    std::fstream f(file, std::ios::in | std::ios::out | std::ios::binary);
    std::string all(static_cast<std::size_t>(fs::file_size(file)), '\0');
    f.read(all.data(), static_cast<std::streamsize>(all.size()));
    f.seekp(static_cast<std::streamoff>(all.find(text)));
    f.put(static_cast<char>(text[0] ^ 1));
}

}  // namespace

int main() {
    reck2::test::Suite suite;
    const fs::path folder = fs::temp_directory_path() / ("reck2-kept-" + std::to_string(std::random_device{}()));
    fs::create_directory(folder);
    const auto fresh = [&] {
        const fs::path file = folder / "a.pack";
        fs::remove(file);
        return file;
    };

    suite.run("what is added is there at once, and in the file for later runs", [&](reck2::test::Suite& t) {
        const fs::path file = fresh();
        kept::Pack pack(file, "format");
        RECK2_CHECK(t, block(pack, 1) == "none" && pack.write() == 0 && !fs::exists(file));
        pack.put(1, bytes("one"), bytes("first"));
        pack.put(2, bytes("two"), bytes(""));
        RECK2_CHECK(t, block(pack, 1) == "one|first" && pack.write() == 2);
        kept::Pack later(file, "format"), other(file, "other format");
        for (kept::Pack* p : {&pack, &later})
            RECK2_CHECK(t, block(*p, 1) == "one|first" && block(*p, 2) == "two|" && block(*p, 3) == "none");
        RECK2_CHECK(t, block(other, 1) == "none");
    });

    suite.run("two engines add to one pack; each block is written once, and one that is open goes on", [&](reck2::test::Suite& t) {
        const fs::path file = fresh();
        kept::Pack a(file, "format"), b(file, "format");
        a.put(1, bytes("one"), bytes("a"));
        a.put(2, bytes("two"), bytes("a"));
        b.put(2, bytes("two"), bytes("b"));
        b.put(3, bytes("three"), bytes("b"));
        RECK2_CHECK(t, a.write() == 2 && b.write() == 1);
        kept::Pack later(file, "format");
        RECK2_CHECK(t, block(later, 1) == "one|a" && block(later, 2) == "two|a" && block(later, 3) == "three|b");
        RECK2_CHECK(t, block(a, 1) == "one|a" && block(a, 3) == "none" && !fs::exists(file.string() + ".lock"));
    });

    suite.run("a damaged block is refused, alone, and can be replaced", [&](reck2::test::Suite& t) {
        const fs::path file = fresh();
        {
            kept::Pack pack(file, "format");
            pack.put(1, bytes("one"), bytes("a long first block"));
            pack.put(2, bytes("two"), bytes("second"));
            pack.write();
        }
        flip(file, "long");
        kept::Pack pack(file, "format");
        RECK2_CHECK(t, block(pack, 1) == "damaged" && block(pack, 2) == "two|second");
        pack.put(1, bytes("one"), bytes("made again"));
        RECK2_CHECK(t, pack.write() == 1);
        kept::Pack later(file, "format");
        RECK2_CHECK(t, block(later, 1) == "one|made again" && block(later, 2) == "two|second");
    });

    suite.run("a file that is cut short or no pack counts as empty, and is begun anew", [&](reck2::test::Suite& t) {
        for (const bool foreign : {false, true}) {
            const fs::path file = fresh();
            if (foreign)
                std::ofstream(file) << std::string(1000, 'x');
            kept::Pack first(file, "format");
            first.put(1, bytes("one"), bytes("first"));
            RECK2_CHECK(t, first.write() == 1);
            if (!foreign)
                fs::resize_file(file, fs::file_size(file) - 1);
            kept::Pack pack(file, "format");
            RECK2_CHECK(t, block(pack, 1) == (foreign ? "one|first" : "none"));
            pack.put(2, bytes("two"), bytes("second"));
            RECK2_CHECK(t, pack.write() == 1);
            kept::Pack later(file, "format");
            RECK2_CHECK(t, block(later, 2) == "two|second");
        }
    });

    suite.run("a checksum sees every change of one bit, at every length", [&](reck2::test::Suite& t) {
        std::array<char, 150> data{};
        for (std::size_t size = 0; size <= data.size(); ++size) {
            const std::uint64_t whole = kept::checksum(data.data(), size);
            RECK2_CHECK(t, size == 0 || whole != kept::checksum(data.data(), size - 1));
            for (std::size_t at = 0; at < size; ++at) {
                data[at] ^= 0x40;
                RECK2_CHECK(t, whole != kept::checksum(data.data(), size));
                data[at] ^= 0x40;
            }
        }
    });

    fs::remove_all(folder);
    return suite.finish();
}
