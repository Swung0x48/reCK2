// reck2-oracle-replay [--tier 0|1] [--log <file>] [--time <file>] <trace file>:
// replays an oracle trace of Ballanced on reCK2 in three passes and prints
// what it compared and the first differences (replay.hpp). --tier 1 runs the
// graph Executes on lean code (tier 1); --log writes the safe-point log;
// --time writes the time table of the script executions. Exit code
// 0 only when every pass is clean; 2 when this build refuses to compare
// (RECK2_SORT is not "original").

#include <cstdio>
#include <fstream>
#include <string>
#include <string_view>

#include "replay.hpp"

namespace {

int usage() {
    std::fprintf(stderr, "usage: reck2-oracle-replay [--tier 0|1] [--log <file>] [--time <file>] <trace file>\n");
    return 1;
}

}  // namespace

int main(int argc, char** argv) {
    reck2::oracle::Options options;
    std::ofstream log;
    std::ofstream time;
    int arg = 1;
    for (; arg + 1 < argc; arg += 2) {
        const std::string_view opt = argv[arg];
        const std::string_view value = argv[arg + 1];
        if (opt == "--tier" && (value == "0" || value == "1")) {
            options.tier1 = value == "1";
        } else if (opt == "--log") {
            log.open(argv[arg + 1], std::ios::binary);
            if (!log) {
                std::fprintf(stderr, "reck2-oracle-replay: cannot write %s\n", argv[arg + 1]);
                return 1;
            }
            options.log = &log;
        } else if (opt == "--time") {
            time.open(argv[arg + 1], std::ios::binary);
            if (!time) {
                std::fprintf(stderr, "reck2-oracle-replay: cannot write %s\n", argv[arg + 1]);
                return 1;
            }
            options.time = &time;
        } else {
            return usage();
        }
    }
    if (arg + 1 != argc)
        return usage();
    std::ifstream in(argv[arg], std::ios::binary);
    if (!in) {
        std::fprintf(stderr, "reck2-oracle-replay: cannot open %s\n", argv[arg]);
        return 1;
    }
    const reck2::oracle::Summary s = reck2::oracle::replay(in, options);
    const std::string text = reck2::oracle::format(s);
    std::fwrite(text.data(), 1, text.size(), stdout);
    if (s.refused)
        return 2;
    return s.ok() ? 0 : 1;
}
