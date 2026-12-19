// The oracle replay (tools/oracle-replay, n1-core.md S9) on the hand-written
// trace tests/data/toy.trace: a root graph with two blocks, a link with a
// delay of 1 that fires in the same execution, a structure rewrite that makes
// it a same-frame link, a block that stays active (return 1), an opaque
// parameter whose length changes and a reference to an object outside the
// walk. Names and numbers in it are made up.

#include <fstream>
#include <sstream>
#include <string>

#include "reck2/program/sort.hpp"
#include "replay.hpp"
#include "test.hpp"

namespace {

std::string toy;

reck2::oracle::Summary run(const std::string& text) {
    std::istringstream in(text);
    return reck2::oracle::replay(in);
}

// The toy trace with one piece of text replaced.
std::string with(const std::string& from, const std::string& to) {
    std::string text = toy;
    const std::size_t at = text.find(from);
    if (at != std::string::npos)
        text.replace(at, from.size(), to);
    return text;
}

}  // namespace

int main(int argc, char** argv) {
    reck2::test::Suite suite;
    std::ifstream file(argc > 1 ? argv[1] : "", std::ios::binary);
    std::ostringstream buf;
    buf << file.rdbuf();
    toy = buf.str();

    if (reck2::program::sort_option_name() != "original") {
        suite.run("a build whose sort is not the original one refuses to compare", [](reck2::test::Suite& t) {
            const reck2::oracle::Summary s = run(toy);
            RECK2_CHECK(t, s.refused && !s.ok());
        });
        return suite.finish();
    }

    suite.run("the toy trace passes all three passes", [](reck2::test::Suite& t) {
        const reck2::oracle::Summary s = run(toy);
        RECK2_CHECK(t, s.ok());
        RECK2_CHECK(t, s.struct_first == 1 && s.struct_rewrite == 1 && s.struct_ok == 2);  // pass 0
        RECK2_CHECK(t, s.finals == 1 && s.finals_ok == 1);                                   // pass 1
        RECK2_CHECK(t, s.records == 3 && s.comparable == 3 && s.same == 3);                  // pass 2
        RECK2_CHECK(t, s.calls == 4 && s.calls_checked == 4);
        RECK2_CHECK(t, s.max_iteration == 9000 && s.delayed_links == 1 && s.outside_refs == 2);
    });

    suite.run("a block return the scheduler acts on differently is a pass 2 difference", [](reck2::test::Suite& t) {
        // With 0, the second block goes inactive, so the root does too.
        const reck2::oracle::Summary s = run(with("call\t2\t10\tret=1", "call\t2\t10\tret=0"));
        RECK2_CHECK(t, s.problem_count == 0 && s.struct_ok == 2 && s.finals_ok == 1);
        RECK2_CHECK(t, s.diff_records == 1 && s.diff_mirror == 1 && s.same == 2 && !s.ok());
    });

    suite.run("children installed in another order fail pass 0", [](reck2::test::Suite& t) {
        const reck2::oracle::Summary s = run(with("subs=#4,#9", "subs=#9,#4"));
        RECK2_CHECK(t, s.problem_count > 0 && s.struct_ok == 1 && s.nc_no_program == 2);
    });

    return suite.finish();
}
