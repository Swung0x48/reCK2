#pragma once

// Replays an oracle trace of Ballanced (docs/spec/oracle-trace.md) on reCK2
// and compares, in three passes (docs/impl/n1-core.md S9). The whole trace
// runs in one VM (docs/impl/n1-handles.md H1): every root's entries in one
// module, found by CK_ID through an object table, their state in one store,
// one interpreter whose frame start runs at every new tick.
// - pass 0, per structure block: the program it writes into the module reads
//   back as the block names it (every entry and reference field, by CK_ID,
//   naming the object table's entry of that CK_ID), gives the walk the block
//   lists, the state loaded from its mirror gives that mirror back byte for
//   byte, every live entry of the module is its CK_ID's table entry, and
//   every other installed root's mirror is the same as before the block (the
//   entries keep their state across it, n1-handles.md H2);
// - pass 1, per root: applying the recorded changes in order (x, c, p, tail)
//   reaches the closing mirror (the file agrees with itself);
// - pass 2, per execution record: the store the previous records left plus
//   the x lines must be CK's start state, with EXECUTEDLASTFRAME right before
//   the x lines (the frame start); tier 0 executes the root once, every
//   block's kernel replaced by one that checks it is the block the record
//   names next, writes that call's c lines and returns its return value; then
//   the whole mirror must equal the start state plus x, every c and p.
//   In a build with the handle layer (RECK2_CK) a call of a prototype with a
//   real kernel runs that kernel instead (the block's unchanged function,
//   through its handle) when real_gate lets it: the items the call changed
//   and its return value must equal the call line and its c lines; a call
//   that differs is counted, and the state the record gives is put back
//   (n1-handles.md H4). The VM, its module, store and object table, is then
//   the handle layer's (reck2::ck::Context), so handles and replay see one.
//   Such a build also loads a compiled prototype's blocks as CK's file
//   loading does when their entry first appears (n1-handles.md H7): bound
//   with InitFctPtrFromGuid and sent CKM_BEHAVIORLOAD, between two loads of
//   the mirror; after that the structure must still read back as its block
//   names it (pass 0), and the function, callback and mask of every such
//   block a structure block lists must be what its line names.
//
// A file with frame records (n1-handles.md H10a) also has them read and
// checked against themselves and the records, and its frames are driven by
// the VM's behaviour manager (H10b): its next-frame table, object list,
// activation pass and execution order must be the file's (frames.cpp).
//
// With tier 1 on (Options), every graph Executes on lean code
// (docs/spec/lean-code.md; docs/impl/n3-compile.md C2) wherever lowering
// takes its root; the comparison is the same.
//
// In both tiers, every call a row of the signature table makes local
// (lean::signature_of) has its c lines checked against the block's reach,
// and the frame lines a call wrote are counted by whether it was local
// (lean-code.md section 11, n3-compile.md C3).
//
// With a time table asked for (Options::time), each replayed record's
// execution and the block calls inside it are timed (Summary::times,
// n3-compile.md CB); nothing else changes.
//
// Records the format marks as not comparable are recognised and counted, and
// carry no weight either way. A tool, not part of the library: it may stop at
// the first malformed line it cannot read past.

#include <array>
#include <cstddef>
#include <cstdint>
#include <istream>
#include <map>
#include <optional>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

#include "reck2/lean/runner.hpp"

namespace reck2::oracle {

struct Options {
    // Graph Executes on tier 1 (the VM's lean::Runner), not tier 0 alone.
    bool tier1 = false;
    // The safe-point log (docs/spec/lean-code.md section 7): a line before
    // every block call of a replayed record and one at its end, with a hash of
    // the parameter values and the called block's own items, and one of the
    // root's whole mirror ("-" before a local call, where tier 1 may hold
    // writes back, n3-compile.md C6). Two runs that differ only in the tier
    // must write the same lines.
    std::ostream* log = nullptr;
    // The time table (format_times, docs/impl/n3-compile.md CB): how long the
    // script executions of pass 2 took, written here at the end. The report
    // is the same with it or without, but for the judge, which does not run
    // with it (its branch keeping would be timed; Summary::judge_off).
    std::ostream* time = nullptr;
    // Tier 1 leaves every path run at one of its tests, in turn
    // (lean::Runner::set_force_exits, n3-compile.md C4); with tier1 only.
    bool force_exits = false;
    // The path listing (Replayer::replay and list_paths, n3-compile.md C4, C5): a line per replayed
    // record, whether every graph Execute in it ran on a path to its end and,
    // when it did, what the judge counted; at the end a line per graph with
    // trees; with tier1 only.
    std::ostream* paths = nullptr;
};

// Why a call of a prototype with a real kernel keeps the replay kernel
// (real_gate, real.cpp). When several hold, the first in this order counts.
enum class Gate : std::uint8_t {
    FunctionNotListed,     // the block's function is not one its row runs (fn=host its load did not give)
    OwnStateLost,          // the block keeps state the trace does not record, and it may no longer be CK's (H7)
    NoFrameTime,           // the block reads the frame time, which the record does not give (H9)
    NoMessages,            // the block reads its owner's last frame messages, which the call does not give (H9)
    SourceOtherRoot,       // an input parameter, its shared chain or its real source is outside the
                           // executing root's walk, in another live root's walk, and the call records
                           // no value of it (an s line, H9)
    SourceUntraced,        // ... outside every live root's walk (the trace records no state of it), and
                           // the call records none, or one the replay cannot use there (H9)
    OperationRule,         // an operation the call evaluates is bound to a function RealOperations lists,
                           // whose rule does not hold (reck2::ck::RealOperation::ready; H8)
    Opaque,                // a real source, or a parameter the call may write, has an opaque type
                           // (oracle-trace.md 4.1)
    TypeUnregistered,      // a parameter the call reads or may write has a type this build does not
                           // register (CK's own types and some of the render engine's classes, n1-handles.md H5, H8)
    SizeMismatch,          // a value the call reads or may write is not the size of its fixed-size type,
                           // or a source's not the size of its input parameter's type
    BlockRule,             // the block's own rule or its function's (reck2::ck::RealBlock::ready,
                           // NamedFunction::ready) does not hold
    Count,
};

// The text of a gate reason, for the report.
const char* gate_name(Gate g);

// The time of the script executions (Options::time), per root: the
// replayed records' Interpreter::execute (total) and, inside it, the
// block calls (the kernel, replay or real, with the replay's own work
// around it); the rest is the scheduling. The clock reads fall inside
// what they time: about one read per execution and one per call in the
// scheduling time, one per call in the call time. A read's cost is
// measured once (read_ns) and reported, not subtracted.
struct Times {
    struct Root {
        std::string name;  // the root line's
        std::uint64_t executions = 0, calls = 0;
        std::int64_t total_ns = 0, calls_ns = 0;
        std::int64_t lowering_ns = 0;  // tier 1: bringing the root's lowering up to date, before the execution
    };
    std::map<int, Root> roots;  // by root number
    double read_ns = 0;         // one clock read, the mean over a run of reads before the replay
    std::int64_t step_ns = 0;   // the smallest nonzero difference of two reads in that run
};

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
    std::uint64_t diff_start = 0;   // records whose start the store held otherwise (see check_start)
    std::uint64_t diff_start_items = 0;

    // The VM.
    std::uint64_t vm_entries = 0;        // entry numbers the module handed out, at the end
    std::uint64_t vm_objects = 0;        // CK_IDs in the object table, at the end
    std::uint64_t mirrors_kept = 0;      // other installed roots' mirrors an install left unchanged
    std::uint64_t shared_entries = 0;    // walk entries another live root's walk already held
    std::uint64_t cross_root_refs = 0;   // X objects that are another live root's walk entry
    std::uint64_t floating_adopted = 0;  // walk entries that were only another root's X object before
    std::uint64_t releases = 0;          // roots that let go of their objects (final gone / last, drop)
    std::uint64_t entries_freed = 0;

    // The x lines of replayed records: the value was already in the store
    // (predicted by the replay; in the two traces only the frame start), or
    // not (written between two records of the root by anything the replay
    // does not model, another traced root's block included).
    std::uint64_t x_in_store = 0;
    std::uint64_t x_not_predicted = 0;
    std::uint64_t x_not_predicted_by_kind[11] = {};  // by mirror item kind
    std::uint64_t x_unclassified = 0;           // in records whose start was loaded whole

    // EXECUTEDLASTFRAME at a record's start, per behaviour item, against the
    // frame start (Interpreter::begin_frame at every new tick). Every case but
    // a predicted clear is a start difference of the record.
    std::uint64_t frame_starts = 0;
    std::uint64_t ff_predicted = 0;    // CK cleared it, the store has it clear
    std::uint64_t ff_missed = 0;       // CK cleared it, the store still has it
    std::uint64_t ff_carried = 0;      // CK kept it, the store has it clear
    std::uint64_t ff_set_outside = 0;  // CK set it between two records, the store has it clear
    std::uint64_t ff_store_only = 0;   // clear in CK at both ends, set in the store
    std::uint64_t ff_struct_records = 0;     // records starting from a structure block: not checked
    std::uint64_t ff_unchecked_records = 0;  // records whose start was loaded whole: not checked
    std::uint64_t ff_pure_clear_lines = 0;   // x lines (all records) that only clear the bit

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
    std::uint64_t refs_read_back = 0;        // reference fields of passing structure blocks read back (pass 0)
    std::uint64_t table_entries_checked = 0;  // live entries found to be their CK_ID's table entry, summed over
                                              // the scans at the end of every pass 0 that got that far

    // Real kernels (docs/impl/n1-handles.md H4 to H7): one row per prototype
    // this build compiled (RealBlocks), none in a build without the handle
    // layer. A call counts under its prototype's GUID whatever its version.
    struct Real {
        std::string name;  // the prototype's name
        std::uint32_t guid1 = 0;
        std::uint32_t guid2 = 0;
        std::uint32_t version = 0;
        std::uint64_t calls = 0;  // replayed calls of the prototype
        std::uint64_t run = 0;    // ... that ran the real kernel
        std::uint64_t same = 0;   // ... whose return value and changed items equal the record
        std::uint64_t gated[static_cast<std::size_t>(Gate::Count)] = {};
        // The calls run real by the name the row gives their function (empty
        // for a row that names none): run, same.
        std::map<std::string, std::pair<std::uint64_t, std::uint64_t>> functions = {};
    };
    std::vector<Real> real;
    std::uint64_t real_not_listed = 0;  // replayed calls of prototypes without a real kernel

    // The load path (H7), in a build with real kernels: blocks of a compiled
    // prototype bound and sent CKM_BEHAVIORLOAD when their entry first
    // appeared, and every line of such a block in a structure block (a
    // rewrite lists it again) against what the load left.
    std::uint64_t loads = 0;
    std::uint64_t loads_failed = 0;     // the binding failed
    std::uint64_t fn_same = 0;          // fn= (none / proto / host) as the function the load left
    std::uint64_t fn_differ = 0;
    std::uint64_t callback_same = 0;    // cb= and cbmask= as the callback and mask the load left
    std::uint64_t callback_differ = 0;
    std::uint64_t callback_retypes = 0;  // parameter types of the structure the load callbacks changed
    std::uint64_t own_state = 0;         // loaded blocks whose row keeps state the trace records only the length of
    std::uint64_t own_state_lost = 0;    // ... whose state the replay could no longer keep as CK's
    // Around the real calls: the handles against their entries before and
    // after each call (check_fields), and what the calls changed outside the
    // block's own entries (the block, its IOs and its parameters): items of
    // the root's mirror (propagation inside the walk), and parameters a
    // destination chain reaches outside it, in another live root's walk
    // (that root's next start shows whether CK wrote the same) or in none.
    std::uint64_t field_checks = 0;     // handles checked, summed over the checks
    std::uint64_t field_differing = 0;  // ... that differed from their entry
    std::uint64_t propagated_items = 0;
    std::uint64_t outside_other_root = 0;
    std::uint64_t outside_untraced = 0;
    // What the real calls took from the call lines (H9): values of objects
    // outside the walk loaded before the call and put back after it, in
    // another live root's walk (equal to the store's value or not: the store
    // holds that root's last record's) or in none; owners given last frame
    // messages; calls with a frame time of their own (a dt line); blocks whose
    // own state was rebuilt by a second load message after a rewrite
    // (RealKernel::state_from_load).
    std::uint64_t reads_other_root_same = 0;
    std::uint64_t reads_other_root_differ = 0;
    std::uint64_t reads_untraced = 0;
    std::uint64_t messages_given = 0;
    std::uint64_t call_times = 0;
    std::uint64_t own_state_rebuilt = 0;

    // Parameter operations (H8). Each operation is bound once, when its entry
    // first appears in a structure block (CKBehavior::HierarchyPostLoad calls
    // CKParameterOperation::Update; Values::bind): to a function
    // RealOperations lists (by name), to none (CK's DoOperation then copies
    // In1's source), or else to the playback operation function, which writes
    // the value the current real call's c lines give its output. Operations
    // met again in a later structure block keep their binding, as CK's do;
    // those whose GUID or types differ by then are counted. In real calls:
    // the operations evaluated by the playback, and the c lines on operation
    // outputs (item kind 6) that the call produced (explained: the block
    // fetched the output) or did not (unexplained; each is also a difference
    // of the call).
    std::map<std::string, std::uint64_t> ops_real;
    std::uint64_t ops_none = 0;
    std::uint64_t ops_played = 0;
    std::uint64_t ops_changed = 0;
    std::uint64_t op_evaluations = 0;
    std::uint64_t op_changes_explained = 0;
    std::uint64_t op_changes_real = 0;  // ... of which a function RealOperations lists wrote
    std::uint64_t op_changes_unexplained = 0;

    // Type lines against the VM's registry (CK's own types), in a build that
    // registers types: equal in name, size, flags and DerivedFrom; differing
    // (a problem); or not registered (a type a plug-in registers), by name.
    // The type index (CKParameterManager::ParameterGuidToType) of a line that
    // has one (H9) against the registry's, for the registered types: equal,
    // or differing (a problem).
    std::uint64_t type_lines = 0;
    std::uint64_t types_same = 0;
    std::uint64_t types_differ = 0;
    std::vector<std::string> types_not_builtin;
    std::uint64_t type_index_same = 0;
    std::uint64_t type_index_differ = 0;

    // Frame records (oracle-trace.md 4.4, n1-handles.md H10a): read and
    // checked against themselves and the records, not driven (frames.cpp).
    struct Frames {
        std::uint64_t frames = 0, passes = 0, orders = 0, ends = 0;  // frame, pass, order, endframe lines
        std::uint64_t objects_lines = 0, scripts_lines = 0;
        // Records with in=-: inside a pass (between its pass and order lines),
        // after a frame's end (executed by the host), anywhere else.
        std::uint64_t pass_records = 0, host_records = 0, other_records = 0;
        // An order line against the pass's records of traced roots (a
        // difference is a problem), and against the object and script lists
        // (the order a subsequence of the objects' scripts in list order).
        std::uint64_t order_same = 0, order_differ = 0, order_in_lists = 0, order_not_in_lists = 0;
        // A pass's next= against the objnext lines since the last pass, and
        // the object list it leaves against the list before it and next=.
        std::uint64_t table_same = 0, table_differ = 0, list_same = 0, list_differ = 0;
        // flag lines: by write and part of the frame; on a live walk's item
        // and in step with the state the records and the earlier flag lines
        // give it (chained) or not (gap: something no line records wrote it
        // before); on no live walk; on a root whose state is not known. A bit
        // a flag line wrote that the root's next start does not have is a
        // contradiction (a problem).
        std::map<std::string, std::uint64_t> flag_causes;
        std::uint64_t flags = 0, flag_chained = 0, flag_gap = 0, flag_outside = 0, flag_unknown = 0;
        std::uint64_t flag_contradicted = 0;
        // Items whose flag-written bits were checked at the close (final
        // alive) rather than at a start. Objects a flag line wrote while no
        // live walk had them: the state bits the last such line left against
        // the first mirror that has the object (EXECUTEDLASTFRAME aside; a
        // count, not a problem: a reset of the script in between leaves no line
        // for its children), or never in a mirror (its CK_ID may have gone to
        // another kind of object).
        std::uint64_t flag_closed = 0, pending_same = 0, pending_differ = 0, pending_never = 0;
        std::uint64_t objnext = 0, sends = 0, delivers = 0;
        // The x lines of kinds 0 to 2 at the starts checked: every changed bit
        // written by a flag line or the frame start's EXECUTEDLASTFRAME clear
        // (explained), not, after an activation with reset of the root (the
        // reset writes the whole graph; H10b predicts it), not otherwise.
        std::uint64_t x_lines = 0, x_explained = 0, x_after_reset = 0, x_unexplained = 0;
        std::uint64_t x_unexplained_by_kind[3] = {};

        // Driving (H10b): the VM's behaviour manager (interp::BehaviorManager)
        // runs every frame, fed with what the world does (the inputs) and
        // checked against what the file says the manager did (the
        // predictions). A failed prediction is a difference (`differences`,
        // in RESULT); the inputs are counted.
        // Predictions: a pass's next= against the manager's table (entries,
        // counts, order); the object list after ManageObjectsActivity against
        // the objects line, or the last one (a differing list is adopted;
        // with next= empty it is a list change no hook records, AddObject
        // and the like, and counted, not a difference; after an order line
        // likewise); the scripts the activation pass acted on against the
        // pass-part flag lines (the same scripts in the same order, the
        // reset where RESETNEXTFRAME was set, the bits of the last line); the
        // order of the scripts the execution loop ran against the records and
        // the order line.
        std::uint64_t table_predicted = 0, table_not_predicted = 0;
        std::uint64_t list_predicted = 0, list_not_predicted = 0, list_adopted = 0;
        std::uint64_t activation_predicted = 0, activation_not_predicted = 0;
        std::uint64_t order_predicted = 0, order_not_predicted = 0;
        std::uint64_t differences = 0;
        // The rules, by the times they fired: objects added and removed by
        // ManageObjectsActivity, sorts and sorts that put ties in another
        // order than a stable sort would, EXECUTEDLASTFRAME bits
        // ResetExecutionTime cleared; scripts activated with and without a
        // reset (of them on placeholders, whose reset only shows in their
        // flag word) and deactivated by the activation pass; scripts run by
        // the loop; RemoveObjectNextFrame lines of the loop (the manager's
        // own; checked through the next pass's table).
        std::uint64_t added = 0, removed = 0, sorts = 0, sorts_ties_moved = 0, reset_time_bits = 0;
        std::uint64_t resets = 0, placeholder_resets = 0, activations = 0, deactivations = 0;
        std::uint64_t scripts_run = 0, own_removals = 0;
        // Inputs: flag lines outside the activation pass applied to the
        // object's entry (Activate, ActivateScript's flags, the message
        // manager's raw bits), by write: in step (before as the entry held
        // it, after as applying the write left it), a write no line records
        // came before (gap: before adopted), after not as applied (a
        // difference; adopted).
        // Flag lines on objects with no entry; activation-pass lines whose
        // before the entry did not hold (adopted before the pass); scripts
        // the pass would act on that have no line (their next-frame bits
        // cleared by a write no line records, cleared before the pass). Scripts
        // the trace had not shown given an entry (a placeholder holding their
        // flag lines' bits); a placeholder's state against the script's first
        // mirror.
        std::map<std::string, std::uint64_t> inputs_same, inputs_gap, inputs_after;
        std::uint64_t inputs_no_entry = 0, activation_gaps = 0, activation_unlined = 0, placeholders = 0;
        std::uint64_t first_mirror_same = 0, first_mirror_differ = 0;
    } frames;

    // Tier 1, when it was on: what the VM's lean::Runner counted.
    std::optional<lean::Counts> lean;
    // Paths (n3-compile.md C4), with tier 1 on: per root number, its replayed
    // executions, those whose graph Executes all ran on a path to the end,
    // and what the Runner counted during them; the distinct exits a forced
    // exit left at, and the test exits there are, at the end.
    struct RootPaths {
        std::uint64_t executions = 0, on_paths = 0;
        lean::Counts counts;
    };
    std::map<int, RootPaths> paths;
    std::pair<std::uint64_t, std::uint64_t> forced_exits{0, 0};
    // The frame-diff judge (n3-compile.md C5, judge.cpp), with tier 1 on: per
    // root number, its executions that ran on paths throughout, judged (or
    // not derived: a problem); their scheduler slots by class, summed, with
    // the violations (an exact slot the record ends otherwise, a rest slot it
    // changes, a derived slot not in the mirror); their parameter items; how
    // many executions had each (exact, may, rest) count of slots; and the
    // scheduler state accesses of tier 0 and of the paths.
    struct Judged {
        std::uint64_t executions = 0, not_derived = 0;
        std::uint64_t exact = 0, may = 0, may_changed = 0, rest = 0;
        std::uint64_t exact_wrong = 0, rest_changed = 0, outside = 0;
        std::uint64_t params_may = 0, params_may_changed = 0, params_rest = 0, params_rest_changed = 0;
        lean::Accesses tier0, path;
        std::map<std::array<std::uint64_t, 3>, std::uint64_t> sizes;
    };
    std::map<int, Judged> judged;
    bool judge_off = false;  // tier 1 with the time table: no judge

    // The time table (Options::time).
    std::optional<Times> times;

    // The signature check (docs/spec/lean-code.md section 11, n3-compile.md
    // C3), in both tiers: per row of lean::signatures(), the local calls
    // replayed, their c lines, and the c lines outside the block's reach
    // (lean::may_change; each a problem).
    struct Signed {
        std::uint64_t calls = 0, changes = 0, outside = 0;
    };
    std::vector<Signed> signed_calls;
    // The read-side census (n3-compile.md C6, lean::operations_reached): per
    // operation GUID, how often a call with a row reaches it; the operations
    // that could not be told (an Op of the old shape); and the calls with a
    // row that are opaque because of the operations they reach (local_block).
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint64_t> operations;
    std::uint64_t operations_untold = 0, opaque_by_operations = 0;
    // Frame lines (flag, send, objnext) whose in= names a call of a record,
    // by where they fell: in a local call (a flag line there is a problem: it
    // writes another behaviour's state bits), in another call, outside any
    // call of the record (call -1), or in a call never replayed (a record not
    // compared or never read, or a call after a divergence). Each line counts
    // once, so the four rows add up to the lines with in= other than "-".
    enum Within : std::uint8_t { InLocal, InOther, InNoCall, InNotReplayed, WithinCount };
    enum FrameKind : std::uint8_t { FrameFlag, FrameSend, FrameObjnext, FrameKindCount };
    std::array<std::array<std::uint64_t, FrameKindCount>, WithinCount> within{};

    // The first problems (reader, pass 0, pass 1) and differences (pass 2),
    // in file order; the counts above count all of them.
    std::uint64_t problem_count = 0;
    std::vector<std::string> problems;
    std::vector<std::string> differences;

    bool ok() const { return !refused && problem_count == 0 && diff_records == 0 && frames.differences == 0; }
};

// Reads the whole trace from `in`. Lists at most `max_listed` problems and
// as many differences.
Summary replay(std::istream& in, const Options& options = {}, std::size_t max_listed = 20);

// The summary as text, one fact per line, ending with a RESULT line. The
// lines of tier 1 start with "lean:" and are there only when it was on; the
// signature check's counts are lean: lines too, so a run with tier 1 off
// gives the report it gave before the check existed.
std::string format(const Summary& s);

// The time table (Summary::times): a line per executed root, sorted by
// scheduling time, then a total line; empty when the replay did not time.
std::string format_times(const Summary& s);

}  // namespace reck2::oracle
