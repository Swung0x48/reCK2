#pragma once

// Replays an oracle trace of Ballanced (docs/spec/oracle-trace.md) on reCK2
// and compares, in three passes (docs/impl/n1-core.md S9):
// - pass 0, per structure block: the program built from it gives the walk the
//   block lists, and the state loaded from its mirror gives that mirror back
//   byte for byte;
// - pass 1, per root: applying the recorded changes in order (x, c, p, tail)
//   reaches the closing mirror (the file agrees with itself);
// - pass 2, per execution record: tier 0 executes the root once, every block's
//   kernel replaced by one that checks it is the block the record names next,
//   writes that call's c lines and returns its return value; then the whole
//   mirror must equal the start state plus x, every c and p.
//
// Records the format marks as not comparable are recognised and counted, and
// carry no weight either way. A tool, not part of the library: it may stop at
// the first malformed line it cannot read past.

#include <cstdint>
#include <istream>
#include <string>
#include <vector>

namespace reck2::oracle {

struct Summary {
    // Set when this build cannot be compared with Ballanced at all (RECK2_SORT
    // is not "original"): nothing else was done.
    bool refused = false;
    std::string refusal;

    // The file.
    std::uint64_t roots = 0;
    std::uint64_t records = 0;
    std::uint64_t calls = 0;  // call lines

    // Pass 0.
    std::uint64_t struct_first = 0;
    std::uint64_t struct_rewrite = 0;
    std::uint64_t struct_ok = 0;

    // Pass 1.
    std::uint64_t finals = 0;  // final lines with a mirror
    std::uint64_t finals_none = 0;
    std::uint64_t finals_ok = 0;

    // Pass 2.
    std::uint64_t comparable = 0;     // records replayed
    std::uint64_t same = 0;           // replayed records with no difference
    std::uint64_t calls_checked = 0;  // kernel calls that matched the record's next call
    std::uint64_t diff_records = 0;   // replayed records with at least one difference
    std::uint64_t diff_wrong_block = 0;
    std::uint64_t diff_missing_calls = 0;
    std::uint64_t diff_extra_calls = 0;
    std::uint64_t diff_end_value = 0;
    std::uint64_t diff_mirror = 0;  // records whose mirror differs at the end
    std::uint64_t diff_items = 0;   // differing items over all those records

    // Records not compared, by reason (a record can have several).
    std::uint64_t nc_break = 0;
    std::uint64_t nc_edited = 0;
    std::uint64_t nc_end_dash = 0;
    std::uint64_t nc_after_final = 0;
    std::uint64_t nc_call_outside = 0;  // a call line with block -1
    std::uint64_t nc_nested = 0;        // in= other than "-"
    std::uint64_t nc_no_program = 0;    // the root had no program that passed pass 0
    std::uint64_t drops = 0;
    std::uint64_t untraced = 0;

    // What the data reaches, read from the file (not counted by the library).
    std::uint64_t max_iteration_lines = 0;
    std::int64_t max_iteration = -1;  // the last value read
    std::uint64_t delayed_links = 0;  // structure links with an initial delay other than 0
    std::uint64_t records_delayed_list = 0;  // replayed records ending with a delayed link in flight
    std::uint64_t records_stack_left = 0;    // replayed records ending with a non-empty iterator stack
    std::uint64_t calls_other_ret = 0;       // call returns other than 0 and 1
    std::uint64_t end_nonzero = 0;           // end values other than 0
    std::uint64_t fn_none_blocks = 0;        // function blocks without a function (fn=none)
    std::uint64_t outside_refs = 0;          // x<CK_ID> references
    std::uint64_t outside_refs_unbuilt = 0;  // ... to a class no entry kind stands for (built as NULL)

    // The first problems (reader, pass 0, pass 1) and differences (pass 2),
    // in file order; the counts above count all of them.
    std::uint64_t problem_count = 0;
    std::vector<std::string> problems;
    std::vector<std::string> differences;

    bool ok() const { return !refused && problem_count == 0 && diff_records == 0; }
};

// Reads the whole trace from `in`. Lists at most `max_listed` problems and
// as many differences.
Summary replay(std::istream& in, std::size_t max_listed = 20);

// The summary as text, one fact per line, ending with a RESULT line.
std::string format(const Summary& s);

}  // namespace reck2::oracle
