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
// tests/data/frames.trace (also made up) has frame records (H10a): two
// frames, a script the second frame's activation pass activates after a
// scene request from the host, and a script of an object outside the
// behaviour manager's list that the host resets and executes after the first
// frame and activates again after the last.

#include <fstream>
#include <sstream>
#include <string>

#include "reck2/program/sort.hpp"
#include "replay.hpp"
#include "test.hpp"

namespace {

std::string toy;
std::string frames;

reck2::oracle::Summary run(const std::string& text) {
    std::istringstream in(text);
    return reck2::oracle::replay(in);
}

// A trace with one piece of text replaced.
std::string with(const std::string& from, const std::string& to, const std::string& trace = toy) {
    std::string text = trace;
    const std::size_t at = text.find(from);
    if (at != std::string::npos)
        text.replace(at, from.size(), to);
    return text;
}

std::string read(const char* path) {
    std::ifstream file(path ? path : "", std::ios::binary);
    std::ostringstream buf;
    buf << file.rdbuf();
    return buf.str();
}

}  // namespace

int main(int argc, char** argv) {
    reck2::test::Suite suite;
    toy = read(argc > 1 ? argv[1] : nullptr);
    frames = read(argc > 2 ? argv[2] : nullptr);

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

    suite.run("the frame records agree with the records", [](reck2::test::Suite& t) {
        const reck2::oracle::Summary s = run(frames);
        const reck2::oracle::Summary::Frames& f = s.frames;
        RECK2_CHECK(t, s.ok() && s.same == 3);
        RECK2_CHECK(t, f.frames == 2 && f.passes == 2 && f.orders == 2 && f.ends == 2);
        RECK2_CHECK(t, f.pass_records == 2 && f.host_records == 1 && f.other_records == 0);
        RECK2_CHECK(t, f.order_same == 2 && f.order_in_lists == 2 && f.table_same == 2 && f.list_same == 1);
        // The scene request, the activation and the next-frame clear chain on
        // the root's flags item; with the frame start they explain its x line.
        RECK2_CHECK(t, f.flags == 5 && f.flag_chained == 4 && f.flag_gap == 0 && f.flag_contradicted == 0);
        RECK2_CHECK(t, f.x_lines == 1 && f.x_explained == 1);
        // The host's reset of the script before its first record: its first
        // mirror has the bits the line left.
        RECK2_CHECK(t, f.flag_outside == 1 && f.pending_same == 1 && f.pending_never == 0);
        // The host's activation after the script's last record: in its closing mirror.
        RECK2_CHECK(t, f.flag_closed == 1);
    });

    suite.run("an order line that is not the pass's records is a problem", [](reck2::test::Suite& t) {
        const reck2::oracle::Summary s = run(with("order\t100\nendframe\nflag", "order\t200,100\nendframe\nflag", frames));
        RECK2_CHECK(t, s.frames.order_differ == 1 && s.problem_count == 1 && !s.ok());
    });

    suite.run("a flag line whose bits the next start lacks is a problem", [](reck2::test::Suite& t) {
        // The activation's ACTIVE never reaches the record: the start differs from it.
        const reck2::oracle::Summary s =
            run(with("10000001\t00000001\tnextframe", "10000001\t00000000\tnextframe", frames));
        RECK2_CHECK(t, s.frames.flag_contradicted == 1 && s.problem_count == 1);
    });

    return suite.finish();
}
