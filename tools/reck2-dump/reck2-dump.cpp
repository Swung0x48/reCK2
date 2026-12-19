// reck2-dump: reads the binary form of a program module and prints its text
// dump and its hash.
//
//   reck2-dump <file>
//
// Exit code 0 on success, 1 on a bad command line, 2 when the file cannot be
// read or does not decode.

#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#include "reck2/codec/binary.hpp"
#include "reck2/codec/text.hpp"

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: reck2-dump <file>\n");
        return 1;
    }
    std::ifstream in(argv[1], std::ios::binary);
    if (!in) {
        std::fprintf(stderr, "reck2-dump: cannot open %s\n", argv[1]);
        return 2;
    }
    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    const std::optional<std::vector<std::uint32_t>> words = reck2::codec::from_bytes(bytes);
    const std::optional<reck2::program::Module> module =
        words ? reck2::codec::decode(*words) : std::optional<reck2::program::Module>();
    if (!module) {
        std::fprintf(stderr, "reck2-dump: %s is not a reck2 program (format %u)\n", argv[1],
                     static_cast<unsigned>(reck2::codec::FormatVersion));
        return 2;
    }
    const std::string text = reck2::codec::dump(*module);
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::printf("hash %016" PRIx64 "\n", reck2::codec::hash(*words));
    return 0;
}
