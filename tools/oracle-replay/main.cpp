// reck2-oracle-replay [--reference | --check] [--leave-every <n>]
//     [--compare-every <n>] [--log <file>] [--log-one] [--time <file>] <trace file>:
// replays an oracle trace of Ballanced on reCK2 in three passes and prints
// what it compared and the first differences (replay.hpp). The graphs run on
// lean code; --reference runs them in the reference interpreter instead;
// --check turns the lean driver's check mode on, --leave-every also leaves the
// bodies at every n-th place; --compare-every compares every n-th record;
// --log writes the safe-point log, --log-one only one call's line per record;
// --time the time tables. Exit code 0 only when every pass is clean; 2
// when this build refuses to compare (RECK2_SORT is not "original").

#include <charconv>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>

#include "replay.hpp"

namespace {

int usage() {
    std::fprintf(stderr,
                 "usage: reck2-oracle-replay [--reference | --check] [--leave-every <n>] [--compare-every <n>] "
                 "[--log <file>] [--log-one] [--time <file>] <trace file>\n");
    return 1;
}

}  // namespace

int main(int argc, char** argv) {
    reck2::oracle::Options options;
    std::ofstream log;
    std::ofstream time;
    const auto open = [](std::ofstream& file, const char* path) {
        file.open(path, std::ios::binary);
        if (!file)
            std::fprintf(stderr, "reck2-oracle-replay: cannot write %s\n", path);
        return static_cast<bool>(file);
    };
    int arg = 1;
    for (; arg + 1 < argc; ++arg) {
        const std::string_view opt = argv[arg];
        if (opt == "--reference" || opt == "--check") {
            (opt == "--check" ? options.check : options.reference) = true;
            continue;
        }
        if (opt == "--log-one") {
            options.log_one = true;
            continue;
        }
        if (arg + 2 >= argc)
            return usage();  // no value, or no trace after it: open nothing
        const char* value = argv[++arg];
        if (opt == "--leave-every" || opt == "--compare-every") {
            const std::string_view number = value;
            std::uint64_t& n = opt == "--leave-every" ? options.leave_every : options.compare_every;
            const auto [end, error] = std::from_chars(number.data(), number.data() + number.size(), n);
            if (error != std::errc() || end != number.data() + number.size() || n == 0)
                return usage();
            options.check |= opt == "--leave-every";
        } else if (opt == "--log") {
            if (!open(log, value))
                return 1;
            options.log = &log;
        } else if (opt == "--time") {
            if (!open(time, value))
                return 1;
            options.time = &time;
        } else {
            return usage();
        }
    }
    if (arg + 1 != argc || (options.check && options.reference))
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
