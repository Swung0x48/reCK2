#pragma once

// The replay's own parts (replay.hpp): the record model and the Replayer, whose
// methods are in replay.cpp (reading, passes 0 to 2) and real.cpp (the real
// kernels: real_gate, the real call and its comparison).

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <istream>
#include <map>
#include <optional>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "real_kernels.hpp"
#include "reck2/interp/interpreter.hpp"
#include "reck2/interp/kernel.hpp"
#include "reck2/lean/block_table.hpp"
#include "reck2/lean/cache.hpp"
#include "reck2/program/program.hpp"
#include "reck2/state/mirror.hpp"
#include "reck2/value/values.hpp"
#include "reck2/vm/vm.hpp"
#include "replay.hpp"
#include "structure.hpp"
#include "trace_lines.hpp"

namespace reck2::oracle {

// --- the record model ----------------------------------------------------------

struct Change {
    std::uint32_t item = 0;
    Bytes value;
};

struct MirrorItem {
    int kind = 0;
    Bytes value;
};

// What a call could read outside the record (oracle-trace.md 4.2, H9): an
// object outside the root's walk with its value when the call began, encoded
// as its mirror item would be; the messages the block's owner received last
// frame.
struct Read {
    std::uint32_t id = 0;  // CK_ID
    Bytes value;
};

struct Messages {
    std::uint32_t owner = 0;  // CK_ID
    std::vector<std::int32_t> types;
};

struct Call {
    std::int32_t block = -1;  // flags item of the block; -1: outside the walk
    std::int32_t ret = 0;
    std::vector<Change> changes;
    std::optional<std::uint32_t> dt;  // the frame time's bits, when not the record's
    std::vector<Read> reads;
    std::optional<Messages> messages;
};

struct Record {
    int root = -1;
    std::int64_t number = 0;
    std::int64_t seq = 0;
    std::uint32_t tick = 0;  // CK's main tick count when it started
    std::optional<std::uint32_t> dt;  // the bits of CKBehaviorContext::DeltaTime (H9; none in older files)
    std::string in;
    bool has_struct = false;
    bool rewrite = false;
    std::vector<std::string> struct_lines;
    std::vector<MirrorItem> mirror;
    std::vector<Change> x;
    std::vector<Call> calls;
    std::vector<Change> p;
    bool broken = false;
    bool edited = false;
    bool end_dash = false;
    std::int32_t end_value = 0;
};

struct RootState {
    bool installed = false;  // its last structure block passed pass 0: root, items, ... are valid
    program::BehaviorId root;
    std::vector<state::ItemRef> items;     // walk(m, root)
    std::vector<bool> opaque;              // per item: an opaque parameter type (oracle-trace.md 4.1)
    std::vector<program::BehaviorId> own_of;  // per item: the block whose own state it is (mark_own), or none
    std::vector<std::int32_t> flags_item;  // per entry number: its BehaviorFlags item, -1 for none
    std::vector<bool> in_walk;             // per entry number: an entry of its walk
    std::vector<std::vector<std::uint32_t>> items_of;  // per entry number: its items in the walk
    std::vector<std::uint32_t> walk_ids;   // CK_IDs it holds, from its last structure block
    std::vector<std::uint32_t> ref_ids;

    bool known = false;     // `expected` holds the state the records reconstruct
    bool synced = false;    // the store holds exactly `expected` (frame start aside)
    bool finished = false;  // its final line was read
    bool dropped = false;
    std::uint32_t id = 0;   // its CK_ID (root line)
    std::string name;       // ... and its name, for the time table
    std::vector<int> kinds;
    std::vector<Bytes> expected;

    // Frame records (frames.cpp): the state bits of its items of kinds 0 to 2
    // since its last record ended, as the flag lines and the frame start give
    // them; the bits flag lines wrote; whether a frame line came since that
    // end and its EXECUTEDLASTFRAME clear was applied; an activation with
    // reset since then.
    bool chain = false;
    std::vector<std::uint32_t> running;
    std::vector<std::uint32_t> touched;
    std::uint64_t chain_frames = 0;
    bool chain_cleared = false;
    bool chain_reset = false;
};

// A type line (oracle-trace.md 4.1).
struct TypeLine {
    bool opaque = false;
    std::uint32_t size = 0;  // DefaultSize
};

// A block the replay loaded (Replayer::load_blocks): what its load left, which
// a later structure block of its root does not undo (CK loads a block once),
// and whether the replay lost the state it keeps (mark_own).
struct Loaded {
    program::Kernel function;
    program::Kernel callback;
    program::PrototypeId binding;
    bool lost = false;
};

// What a call of a block reaches through its parameters (real.cpp).
struct Reach {
    std::vector<program::Ref> chain;  // the input parameters and every one of their shared chains
    std::vector<std::pair<program::ParamInId, program::ParamId>> sources;  // an input with a real source, and it
    std::vector<program::ParamId> writes;  // what it may write: outputs, locals and their destination chains
};

// --- the replay ------------------------------------------------------------------

class Replayer final : private FrameLoop::Follower {
public:
    Replayer(std::istream& in, Summary& s, std::size_t max_listed, RealKernels& real, const Options& options);

    // The clock of the time table (Summary::times).
    using Clock = std::chrono::steady_clock;
    // One read's cost and the smallest step, over a run of reads.
    static void measure_clock(Times& t);

    void run();

private:
    bool next();
    // Reads lines until `done` holds or the file ends.
    void read_lines(const std::function<bool()>& done);
    void problem(const std::string& what);
    void difference(const std::string& what);
    bool read_mirror(std::vector<MirrorItem>& out);
    bool read_record(const std::vector<std::string_view>& head, Record& r);
    void process(Record& r);
    void process_record(Record& r);
    void frame_start(const Record& r);
    void check_type(program::Guid g, Fields& f);
    void sync_handles();
    bool install(const Record& r, int num, RootState& rs);
    bool load_blocks(const Record& r, RootState& rs, const Installed& got, const std::string& head);
    void keep_loaded(const Installed& got);
    void mark_own(RootState& rs);
    void lose_own_state(program::BehaviorId block);
    Loaded* loaded(program::Ref entry);
    std::optional<std::size_t> row_of(const program::Behavior& block) const;
    void hold(const std::vector<std::uint32_t>& walk, const std::vector<std::uint32_t>& refs, int delta);
    void release(RootState& rs);
    void check_start(const Record& r, RootState& rs, const std::map<std::uint32_t, Bytes>& before_x);
    void replay(Record& r, RootState& rs, const std::map<std::uint32_t, Bytes>& before_x);
    bool apply(std::vector<Bytes>& state, const std::vector<Change>& lines);
    bool load(const RootState& rs, std::size_t item, std::span<const std::uint8_t> file_value);
    // What of a value the two sides are compared by: all of it in a reference
    // run, else what is a result (state::result_of).
    Bytes compared_value(const RootState& rs, std::size_t item, const Bytes& value) const;
    Bytes as_file_value(const RootState& rs, std::size_t item, const Bytes& value) const;
    std::int32_t limit_for(std::int64_t seq);
    std::int32_t timed_call(interp::BlockContext& ctx);
    std::int32_t on_call(interp::BlockContext& ctx);
    void check_signature(const Call& c, program::BehaviorId block);
    void check_opened(const Call& c, const program::Behavior& block, const lean::BlockRow& row);
    void log_point(const char* what, program::BehaviorId block);
    void time_compiling(const RootState& rs);
    void count_bodies(const Record& r, const RootState& rs, std::uint64_t executes, const lean::Generic& before);
    std::string where(const Record& r) const;

    // real.cpp
    std::optional<std::int32_t> call_real(interp::BlockContext& ctx, const Call& c);
    std::optional<Gate> real_gate(program::BehaviorId id, const program::Behavior& block, const RealKernel& kernel,
                                  const RealFunction& function, const Reach& reach, const Call& c,
                                  const std::vector<program::Ref>& loaded);
    Reach reach(const program::Behavior& block) const;
    std::optional<Gate> outside(program::Ref entry) const;
    std::vector<std::pair<state::ItemRef, Bytes>> load_reads(const Reach& reach, const Call& c);
    void put_back_reads(const std::vector<std::pair<state::ItemRef, Bytes>>& reads,
                        const std::vector<program::ParamId>& kept);
    void rebuild_own_state(RootState& rs);
    void bind_operations(const Installed& got);
    void play_operation(value::Values& v, program::ParamId out, program::ParamInId in1, program::ParamInId in2);
    std::uint32_t bound_function(program::ParamId out) const;

    // frames.cpp
    bool frame_line(const std::vector<std::string_view>& parts);
    void frame_record(const Record& r);
    void chain_start(const Record& r, RootState& rs);
    void chain_restart(RootState& rs);
    void chain_frame(RootState& rs);
    void flag_line(std::uint32_t id, std::uint32_t before, std::uint32_t after, std::string_view write);
    void order_line(const std::vector<std::uint32_t>& order);
    void pending_check(RootState& rs);
    void chain_close(RootState& rs, const std::vector<MirrorItem>& closing);
    void hold_within(std::string_view in, Summary::FrameKind kind);
    void settle_within(std::optional<std::int64_t> seq);
    // ... and the driving (H10b)
    bool opening_line(const std::vector<std::string_view>& parts) const;
    void open_pass();
    std::vector<std::uint32_t> manage_preview(bool& appended);
    void activated(const FrameLoop::Scripts& acted) override;
    void run(program::BehaviorId script) override;
    void drive_record(const Record& r);
    void drive_objects_line();
    program::BehaviorId script_entry(std::uint32_t id);
    void flag_input(std::uint32_t id, std::uint32_t before, std::uint32_t after, std::string_view write);
    std::optional<std::uint32_t> placeholder_state(std::uint32_t id) const;
    void first_mirror_check(std::uint32_t predicted, const RootState& rs);
    void frame_difference(const std::string& what);

    std::istream& in_;
    Summary& s_;
    std::size_t max_listed_;
    RealKernels& real_;
    vm::Vm& vm_;  // real_'s
    FrameLoop& frames_;  // real_'s
    const Options& options_;
    interp::KernelFn kernel_;
    Hosts hosts_;
    std::map<std::pair<std::uint32_t, std::uint32_t>, Loaded> loaded_;  // by entry (index, generation)
    // The operations bound (bind_operations): by entry, the GUID and the
    // three types they were bound with; and the playback function's number
    // in the registry, made on first use.
    using OperationKey = std::tuple<std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t>;
    std::map<std::pair<std::uint32_t, std::uint32_t>, OperationKey> bound_;
    std::uint32_t playback_ = 0;
    program::Ref stale_;                        // a freed entry number, made on first use
    std::map<std::uint32_t, Holding> holding_;  // CK_ID -> live roots holding it

    std::string line_;
    std::uint64_t lineno_ = 0;
    bool again_ = false;     // the next line is the one read last
    bool given_up_ = false;  // a record or mirror could not be read
    int tail_root_ = -1;     // of the tail line whose x lines come
    std::map<std::pair<std::uint32_t, std::uint32_t>, TypeLine> types_;  // by GUID
    std::map<int, RootState> roots_;
    std::vector<std::pair<std::int64_t, std::int32_t>> limits_;  // (max seq before the line, value)
    std::int64_t max_seq_ = 0;
    std::int64_t tick_ = -1;  // tick of the last record
    std::uint64_t gone_ = 0;
    bool ended_ = false;

    // Frame records (frames.cpp).
    bool in_frame_ = false;  // between a frame line and its endframe
    bool in_pass_ = false;   // between a pass line and its order line
    std::uint32_t frame_tick_ = 0;
    std::uint32_t pass_dt_ = 0;
    std::vector<std::uint32_t> pass_ids_;                   // CK_IDs of the pass's records with in=-, in file order
    std::vector<std::pair<std::uint32_t, std::int32_t>> objects_;  // the object list: CK_ID, priority
    std::vector<std::pair<std::uint32_t, std::int32_t>> objects_before_;  // ... before the pass
    bool objects_before_known_ = false;  // an objects line came before the pass
    std::map<std::uint32_t, std::vector<std::uint32_t>> scripts_;  // per object, its script list
    std::map<std::uint32_t, std::int64_t> objnext_;         // per object, objnext since the last pass
    std::map<std::uint32_t, std::int64_t> next_;            // the pass's next=
    std::map<std::uint32_t, int> root_of_id_;               // CK_ID -> the root its last root line names
    std::map<std::uint32_t, std::uint32_t> pending_;  // CK_ID -> state bits a flag line on no live walk left
    // Frame lines with in=<seq>/<call>, by kind, held until that call is
    // replayed (the lines come before their record; check_signature).
    std::map<std::pair<std::int64_t, std::int32_t>, std::array<std::uint64_t, Summary::FrameKindCount>> within_;

    // Frame driving (frames.cpp, H10b): a behaviour manager runs the frames.
    // From a pass line to the first line that is not an objects, scripts or
    // pass-part flag line (the opening) the lists are taken in and the
    // activation pass's flag lines kept; then the manager runs its pass
    // (open_pass), and for every script of its loop the replay reads on to the
    // end of that script's record (run).
    enum class Stage : std::uint8_t { None, Opening, Loop };
    struct FlagLine {
        std::uint32_t id = 0;
        std::uint32_t before = 0;
        std::uint32_t after = 0;
        bool reset = false;  // activate-reset
    };
    Stage stage_ = Stage::None;
    bool next_empty_ = false;               // the pass's next= was empty
    std::vector<FlagLine> activation_;      // the opening's flag lines
    std::vector<std::uint32_t> unsorted_;   // the list ManageObjectsActivity leaves, before its sort
    bool appended_ = false;                 // ... and whether it sorts
    bool resets_as_lined_ = true;
    std::optional<program::BehaviorId> predicted_;  // the script the loop runs
    bool ran_ = false;                      // ... and its record has been replayed
    std::vector<std::uint32_t> predicted_order_;    // CK_IDs of the scripts the loop ran
    bool pass_diverged_ = false;            // a record of the pass was not the predicted script

    // The call being replayed.
    const Record* rec_ = nullptr;
    const RootState* root_ = nullptr;
    std::size_t cursor_ = 0;
    bool diverged_ = false;
    std::string divergence_;
    bool real_differs_ = false;  // a real call of this record differed from it
    const Call* playing_ = nullptr;  // the real call in progress, whose c lines the playback operations write
    lean::Cache timed_cache_;  // of time_compiling alone
    Times::Root* timed_ = nullptr;  // its root's row while its execution is timed
};

}  // namespace reck2::oracle
