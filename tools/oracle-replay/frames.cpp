// The frame records of an oracle trace (docs/spec/oracle-trace.md 4.4 and 8,
// docs/impl/n1-handles.md H10a, H10b): read and checked against themselves
// and the records, and the frames driven by a behaviour manager (FrameLoop:
// CKBehaviorManager of the script classes, or the VM's): what the world did
// (the lists, the next-frame requests, the flag writes of the host, the scene
// and the message manager) goes in, what the manager does (the next-frame
// table, the object list, the activation pass, the order of the scripts) is
// compared. A file without
// frame records leaves every count at zero and drives nothing.

#include <algorithm>
#include <bit>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "reck2/program/flags.hpp"
#include "reck2/program/program.hpp"
#include "replayer.hpp"

namespace reck2::oracle {

namespace pg = reck2::program;

namespace {

namespace bf = pg::behavior_flags;
constexpr std::uint32_t Elf = bf::ExecutedLastFrame;

// "-" or comma-separated CK_IDs.
bool id_list(std::string_view s, std::vector<std::uint32_t>& out) {
    out.clear();
    if (s == "-")
        return true;
    for (const std::string_view v : split(s, ',')) {
        std::uint32_t id = 0;
        if (!dec(v, id))
            return false;
        out.push_back(id);
    }
    return true;
}

// "-" or comma-separated <CK_ID>:<int> (dec into an int32 takes the sign).
bool pair_list(std::string_view s, std::vector<std::pair<std::uint32_t, std::int32_t>>& out) {
    out.clear();
    if (s == "-")
        return true;
    for (const std::string_view v : split(s, ',')) {
        const std::vector<std::string_view> p = split(v, ':');
        std::uint32_t id = 0;
        std::int32_t n = 0;
        if (p.size() != 2 || !dec(p[0], id) || !dec(p[1], n))
            return false;
        out.emplace_back(id, n);
    }
    return true;
}

// `sub` is `all` with entries left out, in the same order.
bool subsequence(const std::vector<std::uint32_t>& sub, const std::vector<std::uint32_t>& all) {
    std::size_t k = 0;
    for (std::size_t i = 0; i < all.size() && k < sub.size(); ++i)
        if (all[i] == sub[k])
            ++k;
    return k == sub.size();
}

}  // namespace

// One line outside the records that only a file with frame records has;
// false for any other tag.
bool Replayer::frame_line(const std::vector<std::string_view>& parts) {
    Summary::Frames& f = s_.frames;
    const std::string_view tag = parts[0];
    if (tag == "frame") {
        std::uint32_t tick = 0;
        if (parts.size() != 2 || !dec(parts[1], tick)) {
            problem("bad frame line");
        } else if (f.frames > 0 && tick <= frame_tick_) {
            problem("frame " + std::to_string(tick) + " after frame " + std::to_string(frame_tick_));
        } else if (in_frame_) {
            problem("frame line before the last frame's endframe");
        }
        frame_tick_ = tick;
        in_frame_ = true;
        in_pass_ = false;
        ++f.frames;
        frames_.begin_frame();  // CKBehaviorManager::PreProcess
        ++s_.frame_starts;
        return true;
    }
    if (tag == "pass") {
        Fields kv = fields(parts, 1);
        Bytes dt;
        std::vector<std::pair<std::uint32_t, std::int32_t>> next;
        if (!in_frame_ || in_pass_ || !bytes(kv.get("dt"), dt) || dt.size() != 4 || !pair_list(kv.get("next"), next) ||
            !kv.ok) {
            problem("bad pass line, or one outside a frame");
            return true;
        }
        ++f.passes;
        in_pass_ = true;
        pass_dt_ = u32_at(dt, 0);
        pass_ids_.clear();
        objects_before_ = objects_;
        objects_before_known_ = f.objects_lines > 0;
        // CKBehaviorManager::ManageObjectsActivity reads the table the
        // objnext lines since the last pass built (AddObjectNextFrame +1,
        // RemoveObjectNextFrame -1; entries of objects gone are skipped).
        next_.clear();
        for (const auto& [id, n] : next)
            next_[id] += n;
        const auto zero = [](const auto& e) { return e.second == 0; };  // an entry added and removed again
        std::erase_if(objnext_, zero);
        std::erase_if(next_, zero);
        ++(objnext_ == next_ ? f.table_same : f.table_differ);
        objnext_.clear();

        // The manager's table, in its order, is what ManageObjectsActivity
        // reads; the line is CK's (entries of objects gone left out).
        if (frames_.next_frame() == next) {
            ++f.table_predicted;
        } else {
            ++f.table_not_predicted;
            frame_difference("frame " + std::to_string(frame_tick_) + ": next= is not the manager's table");
        }
        next_empty_ = next.empty();
        stage_ = Stage::Opening;
        activation_.clear();
        return true;
    }
    if (tag == "order") {
        std::vector<std::uint32_t> order;
        if (!in_pass_ || parts.size() != 2 || !id_list(parts[1], order)) {
            problem("bad order line, or one outside a pass");
            return true;
        }
        ++f.orders;
        in_pass_ = false;
        order_line(order);
        if (stage_ == Stage::Loop) {
            if (!pass_diverged_ && predicted_order_ == order) {
                ++f.order_predicted;
            } else {
                ++f.order_not_predicted;
                if (!pass_diverged_)
                    frame_difference("frame " + std::to_string(frame_tick_) + ": the order line is not the " +
                                     std::to_string(predicted_order_.size()) + " scripts the manager ran");
            }
        }
        stage_ = Stage::None;
        return true;
    }
    if (tag == "endframe") {
        if (!in_frame_ || in_pass_)
            problem("endframe outside a frame, or inside a pass");
        in_frame_ = false;
        ++f.ends;
        return true;
    }
    if (tag == "objects") {
        if (parts.size() != 2 || !pair_list(parts[1], objects_))
            problem("bad objects line");
        ++f.objects_lines;
        drive_objects_line();
        return true;
    }
    if (tag == "scripts") {
        std::uint32_t id = 0;
        std::vector<std::uint32_t> list;
        if (parts.size() != 3 || !dec(parts[1], id) || !id_list(parts[2], list))
            problem("bad scripts line");
        std::vector<pg::BehaviorId> entries;
        for (const std::uint32_t script : list)
            entries.push_back(script_entry(script));
        frames_.set_scripts(id, std::move(entries));
        scripts_[id] = std::move(list);
        ++f.scripts_lines;
        return true;
    }
    if (tag == "flag") {
        std::uint32_t id = 0;
        std::uint32_t before = 0;
        std::uint32_t after = 0;
        if (parts.size() != 7 || !dec(parts[1], id) || !hex(parts[2], before) || !hex(parts[3], after)) {
            problem("bad flag line");
            return true;
        }
        ++f.flags;
        ++f.flag_causes[std::string(parts[4]) + " " + std::string(parts[5])];
        hold_within(parts[6], Summary::FrameFlag);
        flag_line(id, before, after, parts[4]);
        if (stage_ == Stage::Opening)  // the activation pass's own (opening_line)
            activation_.push_back({id, before, after, parts[4] == "activate-reset"});
        else
            flag_input(id, before, after, parts[4]);
        return true;
    }
    if (tag == "objnext") {
        std::uint32_t id = 0;
        std::int32_t n = 0;
        if (parts.size() != 4 || !dec(parts[1], id) || !dec(parts[2], n)) {
            problem("bad objnext line");
            return true;
        }
        objnext_[id] += n;
        ++f.objnext;
        hold_within(parts[3], Summary::FrameObjnext);
        // In the loop and outside every record only CKBeObject::ExecuteBehaviors
        // writes one: the manager's own. Every other is the
        // world's (CKScene::ActivateScript, ActivateBeObject, ...).
        if (stage_ == Stage::Loop && n == -1 && parts[3] == "in=-")
            ++f.own_removals;
        else if (n > 0)
            frames_.add_object_next_frame(id);
        else
            frames_.remove_object_next_frame(id);
        return true;
    }
    if (tag == "send") {
        if (parts.size() != 6) {
            problem("bad send line");
            return true;
        }
        ++f.sends;
        hold_within(parts.back(), Summary::FrameSend);
        return true;
    }
    if (tag == "deliver") {
        ++f.delivers;
        return true;
    }
    return false;
}

// A frame line's in= field (oracle-trace.md 4.4): "-", or the innermost
// open record's seq and its call in progress (-1 for none). The line is held
// until that call is replayed (check_signature) or its record is done
// (settle_within): the record is written after its lines.
void Replayer::hold_within(std::string_view in, Summary::FrameKind kind) {
    if (in == "in=-")
        return;
    const std::vector<std::string_view> p = split(in.substr(in.rfind('=') + 1), '/');
    std::int64_t seq = 0;
    std::int32_t call = 0;
    if (in.rfind("in=", 0) != 0 || p.size() != 2 || !dec(p[0], seq) || !dec(p[1], call)) {
        problem("bad in= field of a frame line");
        return;
    }
    ++within_[{seq, call}][kind];
}

// The held frame lines of the record `seq` (of every record when none) that
// no replayed call took: outside any call of the record, or in a call that was
// not replayed.
void Replayer::settle_within(std::optional<std::int64_t> seq) {
    auto it = seq ? within_.lower_bound({*seq, std::numeric_limits<std::int32_t>::min()}) : within_.begin();
    while (it != within_.end() && (!seq || it->first.first == *seq)) {
        const Summary::Within where = it->first.second < 0 ? Summary::InNoCall : Summary::InNotReplayed;
        for (std::size_t k = 0; k < Summary::FrameKindCount; ++k)
            s_.within[where][k] += it->second[k];
        it = within_.erase(it);
    }
}

// A record with in=-: inside a pass (its root's CK_ID joins the pass's list
// for the order line), after a frame's end (executed by the host, with the
// frame's tick), or elsewhere; its tick and frame time against its frame's.
// Then its start against the flag lines (chain_start).
void Replayer::frame_record(const Record& r) {
    Summary::Frames& f = s_.frames;
    const auto it = roots_.find(r.root);
    if (f.frames == 0 || it == roots_.end())
        return;
    if (r.in == "-") {
        if (in_pass_) {
            ++f.pass_records;
            pass_ids_.push_back(it->second.id);
            drive_record(r);
            if (r.tick != frame_tick_ || r.dt.value_or(~pass_dt_) != pass_dt_)
                problem(where(r) + ": tick or frame time not its pass's");
        } else if (!in_frame_) {
            ++f.host_records;
            if (r.tick != frame_tick_)
                problem(where(r) + ": tick " + std::to_string(r.tick) + " after frame " + std::to_string(frame_tick_));
        } else {
            ++f.other_records;
        }
    }
    chain_start(r, it->second);
}

// The pass's records of traced roots must be its order line's scripts in that
// order, leaving out the scripts no live root line names (and dropped roots):
// both come from different hooks (CKBeObject::ExecuteBehaviors, the top of
// CKBehavior::Execute). The order must also follow the object list (in its
// order) and each object's script list, and the list must be the one before
// the pass changed by next= (CKBehaviorManager::ManageObjectsActivity: a
// positive count adds the object, a negative one removes it).
void Replayer::order_line(const std::vector<std::uint32_t>& order) {
    Summary::Frames& f = s_.frames;
    std::vector<std::uint32_t> traced;
    for (const std::uint32_t id : order)
        if (const auto r = root_of_id_.find(id); r != root_of_id_.end() && !roots_.at(r->second).dropped)
            traced.push_back(id);
    if (traced == pass_ids_) {
        ++f.order_same;
    } else {
        ++f.order_differ;
        problem("frame " + std::to_string(frame_tick_) + ": the order line has " + std::to_string(traced.size()) +
                " traced scripts, not the " + std::to_string(pass_ids_.size()) + " records of the pass in that order");
    }
    std::vector<std::uint32_t> all;
    for (const auto& [id, priority] : objects_)
        if (const auto s = scripts_.find(id); s != scripts_.end())
            all.insert(all.end(), s->second.begin(), s->second.end());
    ++(subsequence(order, all) ? f.order_in_lists : f.order_not_in_lists);

    // Before the first objects line the list is not known (the host may
    // have added objects with CKBehaviorManager::AddObject before the first
    // frame).
    if (!objects_before_known_)
        return;
    std::set<std::uint32_t> want;
    for (const auto& [id, priority] : objects_before_)
        want.insert(id);
    for (const auto& [id, n] : next_) {
        if (n > 0)
            want.insert(id);
        else if (n < 0)
            want.erase(id);
    }
    std::set<std::uint32_t> have;
    for (const auto& [id, priority] : objects_)
        have.insert(id);
    ++(want == have ? f.list_same : f.list_differ);
}

// A write of state bits outside a record (CKBehavior::Activate, the
// activation pass, CKScene::ActivateScript, the message manager):
// on the item of a live root's walk it must start from the state the records
// and the earlier flag lines give that item (else a gap: a write no line
// records came before it); the bits it writes are then owed to that root's
// next start.
void Replayer::flag_line(std::uint32_t id, std::uint32_t before, std::uint32_t after, std::string_view write) {
    Summary::Frames& f = s_.frames;
    RootState* owner = nullptr;
    std::size_t i = 0;  // a behaviour's first item is its flags, an IO's its only one
    if (const auto obj = vm_.objects.find(id); obj != vm_.objects.end()) {
        const pg::Ref e = obj->second.entry;
        for (auto& [n, rs] : roots_) {
            if (rs.installed && e.index < rs.in_walk.size() && rs.in_walk[e.index]) {
                owner = &rs;
                i = rs.items_of[e.index].front();
                break;
            }
        }
    }
    if (!owner || owner->kinds[i] > 2) {
        ++f.flag_outside;
        pending_[id] = after;
        return;
    }
    RootState& rs = *owner;
    if (!rs.chain) {
        ++f.flag_unknown;
        return;
    }
    chain_frame(rs);
    ++(rs.running[i] == before ? f.flag_chained : f.flag_gap);
    rs.running[i] = after;
    rs.touched[i] |= before ^ after;
    rs.chain_reset = rs.chain_reset || write == "activate-reset";
}

// A structure block's mirror (the record's start) against the state bits the
// last flag line on no live walk left on each of its objects: the script ran
// for the first time, or again after its root was released.
void Replayer::pending_check(RootState& rs) {
    Summary::Frames& f = s_.frames;
    for (auto it = pending_.begin(); rs.installed && it != pending_.end();) {
        const auto obj = vm_.objects.find(it->first);
        const pg::Ref e = obj != vm_.objects.end() ? obj->second.entry : pg::Ref{};
        if (obj == vm_.objects.end() || e.index >= rs.in_walk.size() || !rs.in_walk[e.index]) {
            ++it;
            continue;
        }
        // Another kind of object than a behaviour or an IO: the CK_ID went to
        // a new object after the one the line wrote was destroyed.
        const std::size_t i = rs.items_of[e.index].front();
        if (rs.kinds[i] > 2)
            ++f.pending_never;
        else
            ++(((u32_at(rs.expected[i], 0) ^ it->second) & ~Elf) == 0 ? f.pending_same : f.pending_differ);
        it = pending_.erase(it);
    }
}

// The close (final alive): the bits flag lines wrote since the root's last
// record must be in its closing mirror, as at a start.
void Replayer::chain_close(RootState& rs, const std::vector<MirrorItem>& closing) {
    Summary::Frames& f = s_.frames;
    if (!rs.chain || closing.size() != rs.running.size())
        return;
    for (std::size_t i = 0; i < closing.size(); ++i) {
        if (rs.touched[i] == 0)
            continue;
        ++f.flag_closed;
        if (((rs.running[i] ^ u32_at(closing[i].value, 0)) & rs.touched[i]) != 0) {
            ++f.flag_contradicted;
            problem("root with CK_ID " + std::to_string(rs.id) + ": item " + std::to_string(i) +
                    " closes without the bits a flag line wrote");
        }
    }
}

// The EXECUTEDLASTFRAME clear of CKBehaviorManager::PreProcess, once a frame
// line came after the root's last record ended. No flag line writes the bit,
// so one clear stands for every frame since, applied before the first use.
void Replayer::chain_frame(RootState& rs) {
    if (rs.chain_cleared || s_.frames.frames == rs.chain_frames)
        return;
    rs.chain_cleared = true;
    for (std::size_t i = 0; i < rs.running.size(); ++i)
        if (rs.kinds[i] == 0)
            rs.running[i] &= ~Elf;
}

// A record's start (its x lines on the state its last record ended with)
// against the flag lines since: every bit a flag line wrote must be there
// (a contradiction is a problem), and each x line of kinds 0 to 2 is counted
// by whether the flag lines and the frame start explain all its bits.
void Replayer::chain_start(const Record& r, RootState& rs) {
    Summary::Frames& f = s_.frames;
    if (!rs.chain || r.has_struct || !rs.known)
        return;
    chain_frame(rs);
    std::map<std::uint32_t, std::uint32_t> x;
    for (const Change& ch : r.x)
        if (ch.item < rs.kinds.size() && rs.kinds[ch.item] <= 2)
            x[ch.item] = u32_at(ch.value, 0);
    for (std::size_t i = 0; i < rs.running.size(); ++i) {
        if (rs.kinds[i] > 2)
            continue;
        const std::uint32_t old = u32_at(rs.expected[i], 0);
        const auto at = x.find(static_cast<std::uint32_t>(i));
        const std::uint32_t start = at != x.end() ? at->second : old;
        if (((rs.running[i] ^ start) & rs.touched[i]) != 0) {
            ++f.flag_contradicted;
            problem(where(r) + ": item " + std::to_string(i) + " starts without the bits a flag line wrote");
        }
        const std::uint32_t changed = old ^ start;
        if (changed == 0)
            continue;
        ++f.x_lines;
        const std::uint32_t known = rs.touched[i] | (rs.kinds[i] == 0 && rs.chain_cleared ? Elf : 0);
        if ((changed & ~known) == 0) {
            ++f.x_explained;
        } else if (rs.chain_reset) {
            ++f.x_after_reset;
        } else {
            ++f.x_unexplained;
            ++f.x_unexplained_by_kind[rs.kinds[i]];
        }
    }
}

// After a record: the chain starts again from the state it ended with.
void Replayer::chain_restart(RootState& rs) {
    rs.chain = s_.frames.frames > 0 && rs.known && rs.installed;
    if (!rs.chain)
        return;
    rs.chain_frames = s_.frames.frames;
    rs.chain_cleared = false;
    rs.chain_reset = false;
    rs.running.assign(rs.kinds.size(), 0);
    rs.touched.assign(rs.kinds.size(), 0);
    for (std::size_t i = 0; i < rs.kinds.size(); ++i)
        if (rs.kinds[i] <= 2)
            rs.running[i] = u32_at(rs.expected[i], 0);
}

// --- driving (H10b) ------------------------------------------------------------

void Replayer::frame_difference(const std::string& what) {
    ++s_.frames.differences;
    difference(what);
}

// The lines of a pass's opening: the lists the exporter writes after
// ManageObjectsActivity and the activation pass's flag lines. The first other
// line ends the opening.
bool Replayer::opening_line(const std::vector<std::string_view>& parts) const {
    const std::string_view tag = parts[0];
    return tag == "objects" || tag == "scripts" || (tag == "flag" && parts.size() == 7 && parts[5] == "pass");
}

// The entry the manager holds for a script of an object's list. A script the
// trace has not shown yet (it never ran, so no structure block has it) gets
// a placeholder: a behaviour with only its CK_ID and the SCRIPT flag (the
// list is CKBeObject::m_ScriptArray, which holds scripts; CKScene::Init and
// ActivateScript rely on the flag), holding the state bits its flag lines
// left. Its first structure block takes the entry over, as for any CK_ID the
// table has. A CK_ID whose entry is of another kind gives an empty handle,
// never active. No handle field names a placeholder (it owns nothing and
// nothing owns it), so the handles need no sync after one is made.
pg::BehaviorId Replayer::script_entry(std::uint32_t id) {
    if (const auto it = vm_.objects.find(id); it != vm_.objects.end())
        return vm_.module.as_behavior(it->second.entry);
    const pg::BehaviorId b = vm_.module.new_behavior({});
    pg::Behavior& beh = *vm_.module.behavior_mut(b);
    beh = {};
    beh.flags = bf::Script;
    beh.object_id = id;
    vm_.objects[id] = {b, nullptr};
    vm_.store.sync(vm_.module);
    if (const auto p = pending_.find(id); p != pending_.end())
        vm_.store.modify_flags(b, p->second, ~p->second);
    ++s_.frames.placeholders;
    return b;
}

// The state bits of a placeholder (script_entry) no root holds yet, before
// its first structure block takes the entry over.
std::optional<std::uint32_t> Replayer::placeholder_state(std::uint32_t id) const {
    const auto it = vm_.objects.find(id);
    if (s_.frames.frames == 0 || it == vm_.objects.end() || holding_.count(id))
        return std::nullopt;
    const state::BehaviorRecord* st = vm_.store.behavior(vm_.module.as_behavior(it->second.entry));
    return st ? std::optional<std::uint32_t>(st->flags()) : std::nullopt;
}

// A script's first mirror against the bits the driving left on its
// placeholder: a count (a write no line records shows here too).
void Replayer::first_mirror_check(std::uint32_t predicted, const RootState& rs) {
    if (rs.expected.empty())
        return;
    ++(u32_at(rs.expected[0], 0) == predicted ? s_.frames.first_mirror_same : s_.frames.first_mirror_differ);
}

// An objects line: every priority it gives is the world's (CKBeObject's); its
// order is the list's. In a pass's opening open_pass compares the list;
// elsewhere (after the order line) the list changed by something no hook
// records (CKBehaviorManager::AddObject, RemoveAllObjects, SetPriority's
// sort): a differing list is adopted and counted.
void Replayer::drive_objects_line() {
    std::vector<std::uint32_t> ids;
    for (const auto& [id, priority] : objects_) {
        frames_.set_priority(id, priority);
        ids.push_back(id);
    }
    if (stage_ == Stage::Opening || ids == frames_.objects())
        return;
    ++s_.frames.list_adopted;
    frames_.set_objects(std::move(ids));
}

// What ManageObjectsActivity is about to do, for the counts and for
// open_pass: objects it appends (then sorts) and removes, the
// EXECUTEDLASTFRAME bits the removed objects' script trees hold (its
// ResetExecutionTime clears them); returns the list it leaves, unsorted.
std::vector<std::uint32_t> Replayer::manage_preview(bool& appended) {
    Summary::Frames& f = s_.frames;
    std::vector<std::uint32_t> unsorted = frames_.objects();
    for (const auto& [id, count] : frames_.next_frame()) {
        if (!frames_.known(id))
            continue;
        const auto at = std::find(unsorted.begin(), unsorted.end(), id);
        if (count < 0) {
            ++f.removed;
            std::vector<pg::BehaviorId> todo = frames_.scripts(id);
            std::set<std::uint32_t> seen;
            while (!todo.empty()) {
                const pg::BehaviorId b = todo.back();
                todo.pop_back();
                const pg::Behavior* beh = vm_.module.behavior(b);
                const state::BehaviorRecord* st = vm_.store.behavior(b);
                if (!beh || !st || !seen.insert(b.index).second)
                    continue;
                if (st->flags() & Elf)
                    ++f.reset_time_bits;
                todo.insert(todo.end(), beh->children.begin(), beh->children.end());
            }
            if (at != unsorted.end())
                unsorted.erase(at);
        } else if (count > 0 && at == unsorted.end()) {
            ++f.added;
            unsorted.push_back(id);
            appended = true;
        }
    }
    return unsorted;
}

// The end of a pass's opening: CKBehaviorManager::Execute up to its loop,
// run by the manager (begin_pass), then compared.
// - A pass-part flag line whose before the script's entry does not hold: a
//   write no line records came before (the host's ModifyFlags); its before
//   is adopted first and counted.
// - The object list against the objects line (or the last one): a
//   difference when next= was not empty, else a change no hook records
//   (adopted, counted; the first objects line is one).
// - The scripts the pass acted on, in order, against the scripts of the
//   flag lines in their first order; each with an activate-reset line where
//   its RESETNEXTFRAME was set, and the bits of its last line.
// Then the manager's loop, which runs its scripts through run().
void Replayer::open_pass() {
    Summary::Frames& f = s_.frames;
    stage_ = Stage::Loop;
    std::map<std::uint32_t, const FlagLine*> first;
    std::set<std::uint32_t> reset_lined;
    for (const FlagLine& l : activation_) {
        first.emplace(l.id, &l);
        if (l.reset)
            reset_lined.insert(l.id);
    }
    resets_as_lined_ = true;
    for (const auto& [id, l] : first) {
        const auto obj = vm_.objects.find(id);
        const pg::BehaviorId b =
            obj != vm_.objects.end() ? vm_.module.as_behavior(obj->second.entry) : pg::BehaviorId{};
        const state::BehaviorRecord* st = vm_.store.behavior(b);
        if (st && st->flags() != l->before) {
            ++f.activation_gaps;
            vm_.store.modify_flags(b, l->before, ~l->before);
        }
        resets_as_lined_ = resets_as_lined_ && ((l->before & bf::ResetNextFrame) != 0) == (reset_lined.count(id) > 0);
    }

    bool appended = false;
    std::vector<std::uint32_t> unsorted = manage_preview(appended);

    // A script of that list with ACTIVATENEXTFRAME or DEACTIVATENEXTFRAME
    // always gets a line in the pass (the clear changes its bits, a reset is
    // always written). One the VM holds them on and the file has no line for
    // had them cleared by a write no line records (the host's ModifyFlags
    // after a DeActivate, a state chunk's Load): cleared, counted.
    constexpr std::uint32_t Next = bf::ActivateNextFrame | bf::DeactivateNextFrame | bf::ResetNextFrame;
    for (const std::uint32_t id : unsorted) {
        for (const pg::BehaviorId b : frames_.scripts(id)) {
            const state::BehaviorRecord* st = vm_.store.behavior(b);
            const pg::Behavior* beh = vm_.module.behavior(b);
            if (st && beh && (st->flags() & (bf::ActivateNextFrame | bf::DeactivateNextFrame)) &&
                !first.count(beh->object_id)) {
                ++f.activation_unlined;
                vm_.store.modify_flags(b, 0, Next);
            }
        }
    }

    unsorted_ = std::move(unsorted);
    appended_ = appended;
    predicted_order_.clear();
    pass_diverged_ = false;
    frames_.execute(std::bit_cast<float>(pass_dt_), *this);
    predicted_ = std::nullopt;
}

// The second half: what the manager did up to its loop, compared.
void Replayer::activated(const FrameLoop::Scripts& acted) {
    Summary::Frames& f = s_.frames;
    std::map<std::uint32_t, const FlagLine*> first;
    std::map<std::uint32_t, const FlagLine*> last;
    std::vector<std::uint32_t> lined;
    for (const FlagLine& l : activation_) {
        if (first.emplace(l.id, &l).second)
            lined.push_back(l.id);
        last[l.id] = &l;
    }

    if (appended_) {
        std::vector<std::uint32_t>& unsorted = unsorted_;
        ++f.sorts;
        std::stable_sort(unsorted.begin(), unsorted.end(), [this](std::uint32_t a, std::uint32_t b) {
            return frames_.priority(a) > frames_.priority(b);
        });
        if (unsorted != frames_.objects())
            ++f.sorts_ties_moved;
    }
    if (f.objects_lines > 0) {
        std::vector<std::uint32_t> ids;
        for (const auto& [id, priority] : objects_)
            ids.push_back(id);
        if (ids == frames_.objects()) {
            ++f.list_predicted;
        } else if (next_empty_) {
            ++f.list_adopted;
            frames_.set_objects(std::move(ids));
        } else {
            ++f.list_not_predicted;
            frame_difference("frame " + std::to_string(frame_tick_) + ": the object list is not the manager's");
            frames_.set_objects(std::move(ids));
        }
    }

    std::vector<std::uint32_t> acted_ids;
    bool bits_as_lined = true;
    for (const pg::BehaviorId b : acted) {
        const pg::Behavior* beh = vm_.module.behavior(b);
        const std::uint32_t id = beh ? beh->object_id : 0;
        acted_ids.push_back(id);
        const auto l = first.find(id);
        if (l == first.end())
            continue;
        const std::uint32_t was = l->second->before;
        ++((was & bf::ActivateNextFrame) == 0 ? f.deactivations
                                              : (was & bf::ResetNextFrame) != 0 ? f.resets : f.activations);
        if ((was & bf::ActivateNextFrame) && (was & bf::ResetNextFrame) && !holding_.count(id))
            ++f.placeholder_resets;  // only its flag word shows: no structure of it is known
        const state::BehaviorRecord* st = vm_.store.behavior(b);
        bits_as_lined = bits_as_lined && st && st->flags() == last[id]->after;
    }
    if (acted_ids == lined && resets_as_lined_ && bits_as_lined) {
        f.activation_predicted += acted.size();
    } else {
        ++f.activation_not_predicted;
        frame_difference("frame " + std::to_string(frame_tick_) + ": the activation pass acted on " +
                         std::to_string(acted.size()) + " scripts, the flag lines name " +
                         std::to_string(lined.size()) + " (or their reset or bits differ)");
        for (const auto& [id, l] : last)  // the file's bits, so the next prediction starts from CK's
            if (const auto obj = vm_.objects.find(id); obj != vm_.objects.end())
                vm_.store.modify_flags(vm_.module.as_behavior(obj->second.entry), l->after, ~l->after);
    }
}

// The loop has come to a script: the lines up to the end of its record are what it did.
void Replayer::run(pg::BehaviorId script) {
    if (stage_ != Stage::Loop || pass_diverged_)
        return;
    predicted_ = script;
    ++s_.frames.scripts_run;
    const pg::Behavior* beh = vm_.module.behavior(script);
    predicted_order_.push_back(beh ? beh->object_id : 0);
    ran_ = false;
    read_lines([this] { return ran_ || stage_ != Stage::Loop; });
    if (!ran_)
        stage_ = Stage::None;  // the order line, or the end of the file, came instead
}

// A record of the pass must be the script the loop runs next. After the
// first one that is not, the pass is not followed any further (its other
// records are not checked and the manager's other scripts do not run), and
// the next pass starts again.
void Replayer::drive_record(const Record& r) {
    if (stage_ != Stage::Loop || pass_diverged_)
        return;
    const RootState& rs = roots_.at(r.root);
    const pg::Behavior* beh = predicted_ ? vm_.module.behavior(*predicted_) : nullptr;
    if (beh && beh->object_id == rs.id)
        return;
    pass_diverged_ = true;
    frame_difference(where(r) + ": the manager runs " +
                     (beh ? "the script with CK_ID " + std::to_string(beh->object_id) : std::string("nothing")) +
                     " here");
}

// A flag line outside the activation pass: what the world did to a
// behaviour or an IO, applied to its entry. A behaviour gets CKBehavior::
// Activate (reset for activate-reset) or CKScene::ActivateScript's flags
// (scene; FrameLoop::request), every other write (the message
// manager's wake) its raw bits; an IO its raw bits (io). Before must be what
// the entry holds (else a gap: adopted first), after what applying left
// (else a difference, and adopted). Objects with no entry keep their bits for
// a placeholder (pending_, flag_line).
void Replayer::flag_input(std::uint32_t id, std::uint32_t before, std::uint32_t after, std::string_view write) {
    Summary::Frames& f = s_.frames;
    const auto obj = vm_.objects.find(id);
    if (obj == vm_.objects.end()) {
        ++f.inputs_no_entry;
        return;
    }
    const pg::Ref e = obj->second.entry;
    const std::string key(write);
    const bool io = vm_.module.kind(e) == pg::Kind::Io;
    const auto bits = [&]() -> std::optional<std::uint32_t> {
        if (const std::uint32_t* const port = io ? vm_.store.io(vm_.module.as_io(e)) : nullptr)
            return *port;
        const state::BehaviorRecord* const st = vm_.store.behavior(vm_.module.as_behavior(e));
        return st ? std::optional<std::uint32_t>(st->flags()) : std::nullopt;
    };
    const auto write_bits = [&](std::uint32_t value) {
        if (io)
            vm_.store.set_io(vm_.module.as_io(e), value);
        else
            vm_.store.modify_flags(vm_.module.as_behavior(e), value, ~value);
    };
    if (!bits()) {
        ++f.inputs_no_entry;
        return;
    }
    bool in_step = true;
    if (bits() != before) {
        ++f.inputs_gap[key];
        write_bits(before);
        in_step = false;
    }
    if (vm_.module.kind(e) == pg::Kind::Behavior && (write == "activate" || write == "activate-reset")) {
        frames_.activate(vm_.module.as_behavior(e), (after & bf::Active) != 0, write == "activate-reset");
    } else if (vm_.module.kind(e) == pg::Kind::Behavior && write == "scene" && (after & bf::ActivateNextFrame)) {
        frames_.request(vm_.module.as_behavior(e), true, (after & bf::ResetNextFrame) != 0);
    } else if (vm_.module.kind(e) == pg::Kind::Behavior && write == "scene" && (after & bf::DeactivateNextFrame)) {
        frames_.request(vm_.module.as_behavior(e), false, false);
    } else {
        write_bits(after);
    }
    if (bits() != after) {  // only after Activate or ActivateScript's flags: reCK2's result, a difference
        ++f.inputs_after[key];
        frame_difference("a " + key + " flag line on CK_ID " + std::to_string(id) + " leaves other bits than the VM's");
        write_bits(after);
        in_step = false;
    }
    if (in_step)
        ++f.inputs_same[key];
}

}  // namespace reck2::oracle
