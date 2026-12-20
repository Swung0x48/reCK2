// The oracle replay (tools/oracle-replay, n1-core.md S9, n1-handles.md H1)
// on the hand-written trace tests/data/toy.trace. Names and numbers in it are
// made up. Root 0: a graph with two blocks, a link with a delay of 1 that
// fires in the same execution, a structure rewrite that makes it a same-frame
// link, a block that stays active (return 1), an opaque parameter whose
// length changes and a reference to an object outside its walk. Root 1 has
// that object as a local parameter of its own (one entry for both, which
// pass 0 checks against the object table), runs
// twice under one tick label (the second start still has EXECUTEDLASTFRAME:
// no frame start in between) and lives through root 0's rewrite (the store is
// rebuilt). Root 2 is destroyed (final gone) and root 3 takes its CK_ID.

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

    suite.run("the toy trace passes all three passes in one VM", [](reck2::test::Suite& t) {
        const reck2::oracle::Summary s = run(toy);
        RECK2_CHECK(t, s.ok());
        RECK2_CHECK(t, s.struct_first == 4 && s.struct_rewrite == 1 && s.struct_ok == 5);  // pass 0
        RECK2_CHECK(t, s.finals == 4 && s.finals_ok == 4);                                   // pass 1
        RECK2_CHECK(t, s.records == 8 && s.comparable == 8 && s.same == 8);                  // pass 2
        RECK2_CHECK(t, s.calls == 4 && s.calls_checked == 4);
        RECK2_CHECK(t, s.max_iteration == 9000 && s.delayed_links == 1 && s.outside_refs == 2);
        // The object table: root 1's local is the entry root 0 references;
        // root 2's CK_ID is free again for root 3.
        RECK2_CHECK(t, s.floating_adopted == 1 && s.cross_root_refs == 1 && s.shared_entries == 0);
        // Every install leaves the other installed roots' state alone, root 0's
        // rewrite included: 0 + 1 + 1 + 2 + 2 mirrors compared.
        RECK2_CHECK(t, s.mirrors_kept == 6 && s.releases == 1 && s.entries_freed == 1);
        RECK2_CHECK(t, s.x_in_store == 2 && s.x_not_predicted == 3 && s.diff_start == 0);
        RECK2_CHECK(t, s.refs_read_back == 78 && s.table_entries_checked == 81);  // each live entry is its table entry
        // The frame start: at each new tick label only.
        RECK2_CHECK(t, s.frame_starts == 6 && s.ff_predicted == 3 && s.ff_struct_records == 5);
        RECK2_CHECK(t, s.ff_missed == 0 && s.ff_carried == 0 && s.ff_set_outside == 0 && s.ff_store_only == 0);
    });

    suite.run("an EXECUTEDLASTFRAME clear the frame start does not predict is a difference", [](reck2::test::Suite& t) {
        // CK clears the bit between two records with the same tick label.
        const reck2::oracle::Summary s = run(with("x\t0\t01002000", "x\t0\t01000000"));
        RECK2_CHECK(t, s.problem_count == 0 && s.ff_missed == 1 && s.diff_start == 1);
        RECK2_CHECK(t, s.diff_records == 1 && s.same == 7 && !s.ok());
    });

    suite.run("a block return the scheduler acts on differently is a pass 2 difference", [](reck2::test::Suite& t) {
        // With 0, the second block goes inactive, so the root does too.
        const reck2::oracle::Summary s = run(with("call\t2\t10\tret=1", "call\t2\t10\tret=0"));
        RECK2_CHECK(t, s.problem_count == 0 && s.struct_ok == 5 && s.finals_ok == 4);
        RECK2_CHECK(t, s.diff_records == 1 && s.diff_mirror == 1 && s.same == 7 && !s.ok());
    });

    suite.run("children installed in another order fail pass 0", [](reck2::test::Suite& t) {
        const reck2::oracle::Summary s = run(with("subs=#4,#9", "subs=#9,#4"));
        RECK2_CHECK(t, s.problem_count > 0 && s.struct_ok == 4 && s.nc_no_program == 2);
    });

    return suite.finish();
}
