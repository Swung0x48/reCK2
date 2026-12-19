// reck2-oracle-replay <trace file>: replays an oracle trace of Ballanced on
// reCK2 in three passes and prints what it compared and the first
// differences (replay.hpp). Exit code 0 only when every pass is clean; 2
// when this build refuses to compare (RECK2_SORT is not "original").

#include <cstdio>
#include <fstream>
#include <string>

#include "replay.hpp"

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: reck2-oracle-replay <trace file>\n");
        return 1;
    }
    std::ifstream in(argv[1], std::ios::binary);
    if (!in) {
        std::fprintf(stderr, "reck2-oracle-replay: cannot open %s\n", argv[1]);
        return 1;
    }
    const reck2::oracle::Summary s = reck2::oracle::replay(in);
    const std::string text = reck2::oracle::format(s);
    std::fwrite(text.data(), 1, text.size(), stdout);
    if (s.refused)
        return 2;
    return s.ok() ? 0 : 1;
}
