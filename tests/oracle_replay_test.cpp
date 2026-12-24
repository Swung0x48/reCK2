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
// tests/data/frames.trace (also made up) has frame records (H10a) and is
// driven by the behaviour manager (H10b): three frames; a script the second
// frame's activation pass activates after a scene request from the host; a
// script earlier in the same object's list that the first script activates
// while it runs (the loop has passed it: it runs in the third frame, its
// first record); and a script of an object outside the manager's list that
// the host resets and executes after the first frame and activates again
// after the last. Both traces also run in the reference interpreter: the
// toy's rewrite changes a link's delay, a constant of its lean code, so code
// kept across it would schedule the old link.
// tests/data/time_messages.trace (made up, H9) calls Switch On Message, a
// prototype with a row in the signature table (n3-compile.md C3).

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

#include "reck2/lean/signature.hpp"
#include "reck2/program/sort.hpp"
#include "replay.hpp"
#include "test.hpp"

namespace {

std::string toy;
std::string frames;
std::string time_messages;

reck2::oracle::Summary run(const std::string& text, const reck2::oracle::Options& options = {}) {
    std::istringstream in(text);
    return reck2::oracle::replay(in, options);
}

// A report without what only one of the two runners has: the lean: lines, and the prediction of EXECUTEDLASTFRAME.
std::string comparable(const std::string& report) {
    std::istringstream in(report);
    std::string out;
    for (std::string line; std::getline(in, line);)
        if (line.rfind("lean:", 0) != 0 && line.find("EXECUTEDLASTFRAME cleared by CK") == std::string::npos)
            out += line + '\n';
    return out;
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
    time_messages = read(argc > 3 ? argv[3] : nullptr);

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
        RECK2_CHECK(t, s.frame_starts == 6 && s.ff_struct_records == 5);
        RECK2_CHECK(t, s.ff_missed == 0 && s.ff_carried == 0 && s.ff_set_outside == 0 && s.ff_store_only == 0);
    });

    suite.run("an EXECUTEDLASTFRAME clear the frame start does not predict is a difference", [](reck2::test::Suite& t) {
        // CK clears the bit between two records with the same tick label.
        const reck2::oracle::Summary s = run(with("x\t0\t01002000", "x\t0\t01000000"), {.reference = true});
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
        RECK2_CHECK(t, s.ok() && s.same == 4);
        RECK2_CHECK(t, f.frames == 3 && f.passes == 3 && f.orders == 3 && f.ends == 3);
        RECK2_CHECK(t, f.pass_records == 3 && f.host_records == 1 && f.other_records == 0);
        RECK2_CHECK(t, f.order_same == 3 && f.order_in_lists == 3 && f.table_same == 3 && f.list_same == 2);
        // The scene request, the activation and the next-frame clear chain on
        // the root's flags item; with the frame start they explain its x line.
        RECK2_CHECK(t, f.flags == 8 && f.flag_chained == 4 && f.flag_gap == 0 && f.flag_contradicted == 0);
        RECK2_CHECK(t, f.x_lines == 1 && f.x_explained == 1);
        // The host's resets and the activation by the running script, before
        // the scripts' first records: their first mirrors have the bits the
        // last line left.
        RECK2_CHECK(t, f.flag_outside == 4 && f.pending_same == 3 && f.pending_never == 0);
        // The host's activation after the script's last record: in its closing mirror.
        RECK2_CHECK(t, f.flag_closed == 1);
        // Driven: every table, list, activation and order as predicted; the
        // later script waits a frame; its placeholder held its first mirror's bits.
        RECK2_CHECK(t, f.table_predicted == 3 && f.list_predicted == 3 && f.list_adopted == 0);
        RECK2_CHECK(t, f.activation_predicted == 1 && f.order_predicted == 3 && f.differences == 0);
        RECK2_CHECK(t, f.scripts_run == 3 && f.added == 1 && f.sorts == 1);
        RECK2_CHECK(t, f.placeholders == 2 && f.first_mirror_same == 2 && f.first_mirror_differ == 0);
    });

    suite.run("an order line that is not the pass's records is a problem", [](reck2::test::Suite& t) {
        const reck2::oracle::Summary s =
            run(with("order\t100\nendframe\nframe", "order\t200,100\nendframe\nframe", frames));
        RECK2_CHECK(t, s.frames.order_differ == 1 && s.problem_count == 1 && !s.ok());
        RECK2_CHECK(t, s.frames.order_not_predicted == 1 && s.frames.differences == 1);
    });

    suite.run("a flag line whose bits the next start lacks is a problem", [](reck2::test::Suite& t) {
        // The activation's ACTIVE never reaches the record: the start differs from it.
        const reck2::oracle::Summary s =
            run(with("90000001\t80000001\tnextframe", "90000001\t80000000\tnextframe", frames));
        RECK2_CHECK(t, s.frames.flag_contradicted == 1 && s.problem_count == 1);
        // ... and not what the manager's activation pass left. Taking the
        // line's bits, the manager runs nothing: the record and, through the
        // object's RemoveObjectNextFrame, the next table differ too.
        RECK2_CHECK(t, s.frames.activation_not_predicted == 1 && s.frames.table_not_predicted == 1 &&
                           s.frames.differences == 3);
    });

    suite.run("lean code replays the traces as the reference interpreter does, safe-point log included; its check "
              "mode agrees",
              [](reck2::test::Suite& t) {
                  for (const std::string* trace : {&toy, &frames}) {
                      std::ostringstream log0;
                      std::ostringstream log1;
                      const reck2::oracle::Summary s0 = run(*trace, {.reference = true, .log = &log0});
                      const reck2::oracle::Summary s1 = run(*trace, {.log = &log1});
                      const reck2::oracle::Summary s2 = run(*trace, {.check = true});
                      RECK2_CHECK(t, s0.ok() && s1.ok() && s2.ok() && !s0.lean);
                      RECK2_CHECK(t, comparable(reck2::oracle::format(s1)) == comparable(reck2::oracle::format(s0)));
                      RECK2_CHECK(t, !log0.str().empty() && log1.str() == log0.str());
                      RECK2_CHECK(t, s0.reference_executes == s1.lean_executes && s1.lean_executes > 0);
                      RECK2_CHECK(t, s0.lean_executes == 0 && s1.reference_executes == 0);
                      // Every script's code was ready before its execution.
                      if (RECK2_CHECK(t, s1.lean.has_value()))
                          RECK2_CHECK(t, s1.lean->batch > 0 && s1.lean->on_the_spot == 0 && s1.lean->stops == 0);
                  }
              });

    suite.run("a local call's c lines are in its reach; frame lines in it are counted, a flag line is a problem",
              [](reck2::test::Suite& t) {
                  using S = reck2::oracle::Summary;
                  std::size_t row = 0;
                  while (row < reck2::lean::block_table().size() &&
                         std::string(reck2::lean::block_table()[row].name) != "Switch On Message")
                      ++row;
                  // Call 2: the block clears its On input and activates its first output.
                  const S s = run(time_messages);
                  RECK2_CHECK(t, s.ok() && s.signed_calls.size() == reck2::lean::block_table().size());
                  if (!RECK2_CHECK(t, row < s.signed_calls.size()))
                      return;
                  const S::Signed& n = s.signed_calls[row];
                  RECK2_CHECK(t, n.calls == 1 && n.changes == 2 && n.outside == 0);
                  // Lines the exporter would write inside call 2 (local), call 1
                  // (Delayer, made one of a version without a row) and outside any call of the record.
                  const S f = run(with("exec\t0\t1\tseq=1",
                                       "flag\t999\t00000000\t00000001\tactivate\tloop\tin=1/2\n"
                                       "send\t3\tsingle\tsender=50\tto=50\tin=1/2\n"
                                       "send\t3\tsingle\tsender=50\tto=50\tin=1/1\n"
                                       "objnext\t50\t1\tin=1/-1\n"
                                       "exec\t0\t1\tseq=1",
                                       with("ver=20000", "ver=10000", time_messages)));
                  RECK2_CHECK(t, f.within[S::InLocal][S::FrameFlag] == 1 && f.within[S::InLocal][S::FrameSend] == 1);
                  RECK2_CHECK(t, f.within[S::InOther][S::FrameSend] == 1 && f.within[S::InNoCall][S::FrameObjnext] == 1);
                  RECK2_CHECK(t, f.problem_count == 1 && f.diff_records == 0);
              });

    return suite.finish();
}
