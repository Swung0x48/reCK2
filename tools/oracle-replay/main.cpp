// reck2-oracle-replay [--tier 0|1] [--force-exits] [--log <file>] [--time <file>] [--paths <file>] <trace file>:
// replays an oracle trace of Ballanced on reCK2 in three passes and prints
// what it compared and the first differences (replay.hpp). --tier 1 runs the
// graph Executes on lean code (tier 1); --force-exits (tier 1) leaves every
// path run at one of its tests; --log writes the safe-point log; --time
// writes the time table of the script executions; --paths (tier 1) lists
// per record whether it ran on paths throughout, and the graphs' trees. Exit
// code 0 only when every pass is clean; 2 when this build refuses to compare
// (RECK2_SORT is not "original").

#include <cstdio>
#include <fstream>
#include <string>
#include <string_view>

#include "replay.hpp"

namespace {

int usage() {
    std::fprintf(stderr,
                 "usage: reck2-oracle-replay [--tier 0|1] [--force-exits] [--log <file>] [--time <file>] "
                 "[--paths <file>] <trace file>\n");
    return 1;
}

}  // namespace

int main(int argc, char** argv) {
    reck2::oracle::Options options;
    std::ofstream log;
    std::ofstream time;
    std::ofstream paths;
    const auto open = [](std::ofstream& file, const char* path) {
        file.open(path, std::ios::binary);
        if (!file)
            std::fprintf(stderr, "reck2-oracle-replay: cannot write %s\n", path);
        return static_cast<bool>(file);
    };
    int arg = 1;
    for (; arg + 1 < argc; ++arg) {
        const std::string_view opt = argv[arg];
        if (opt == "--force-exits") {
            options.force_exits = true;
            continue;
        }
        if (arg + 2 >= argc)
            return usage();  // no value, or no trace after it: open nothing
        const char* value = argv[++arg];
        if (opt == "--tier" && (std::string_view(value) == "0" || std::string_view(value) == "1")) {
            options.tier1 = std::string_view(value) == "1";
        } else if (opt == "--log") {
            if (!open(log, value))
                return 1;
            options.log = &log;
        } else if (opt == "--time") {
            if (!open(time, value))
                return 1;
            options.time = &time;
        } else if (opt == "--paths") {
            if (!open(paths, value))
                return 1;
            options.paths = &paths;
        } else {
            return usage();
        }
    }
    if (arg + 1 != argc || (options.force_exits && !options.tier1))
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
