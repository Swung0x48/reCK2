// reck2-dump: reads the binary form of a program module and prints its text
// dump and its hash.
//
//   reck2-dump [--lean] <file>
//
// With --lean it prints, instead of the module, the lean code of every root
// graph (docs/spec/lean-code.md section 9), by entry number.
//
// Exit code 0 on success, 1 on a bad command line, 2 when the file cannot be
// read or does not decode.

#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "reck2/codec/binary.hpp"
#include "reck2/codec/text.hpp"
#include "reck2/lean/code.hpp"
#include "reck2/lean/store_host.hpp"
#include "reck2/lean/text.hpp"
#include "reck2/program/program.hpp"
#include "reck2/state/store.hpp"

namespace {

// The lean code of every root graph: a live behaviour without a live parent
// that Execute runs as a graph. The store is only the form the front end
// reads the program in.
std::string lean_text(const reck2::program::Module& m) {
    using namespace reck2::program;
    reck2::state::Store store;
    store.sync(m);
    std::string text;
    for (std::uint32_t n = 0; n < m.entry_count(); ++n) {
        const BehaviorId b = m.as_behavior(m.entry(n));
        reck2::state::BehaviorRecord* graph = store.behavior(b);
        if (!graph || graph->runs != reck2::state::Runs::Graph || m.behavior(m.behavior(b)->parent))
            continue;
        const reck2::lean::StoreReading r = reck2::lean::read(m, *graph, {}, {});
        text += reck2::lean::dump(m, r, reck2::lean::compile(r.source));
    }
    return text;
}

}  // namespace

int main(int argc, char** argv) {
    const bool lean = argc == 3 && std::string_view(argv[1]) == "--lean";
    if (argc != 2 && !lean) {
        std::fprintf(stderr, "usage: reck2-dump [--lean] <file>\n");
        return 1;
    }
    const char* path = argv[argc - 1];
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        std::fprintf(stderr, "reck2-dump: cannot open %s\n", path);
        return 2;
    }
    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    const std::optional<std::vector<std::uint32_t>> words = reck2::codec::from_bytes(bytes);
    const std::optional<reck2::program::Module> module =
        words ? reck2::codec::decode(*words) : std::optional<reck2::program::Module>();
    if (!module) {
        std::fprintf(stderr, "reck2-dump: %s is not a reck2 program (format %u)\n", path,
                     static_cast<unsigned>(reck2::codec::FormatVersion));
        return 2;
    }
    const std::string text = lean ? lean_text(*module) : reck2::codec::dump(*module);
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::printf("hash %016" PRIx64 "\n", reck2::codec::hash(*words));
    return 0;
}
