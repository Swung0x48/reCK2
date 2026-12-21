// The frame records of an oracle trace (docs/spec/oracle-trace.md 4.4 and 8,
// docs/impl/n1-handles.md H10a): read and checked against themselves and the
// records. Nothing here drives the scheduler; a file without frame records
// leaves every count at zero.

#include <cstdint>
#include <map>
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

constexpr std::uint32_t Elf = pg::behavior_flags::ExecutedLastFrame;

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
        return true;
    }
    if (tag == "scripts") {
        std::uint32_t id = 0;
        std::vector<std::uint32_t> list;
        if (parts.size() != 3 || !dec(parts[1], id) || !id_list(parts[2], list))
            problem("bad scripts line");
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
        flag_line(id, before, after, parts[4]);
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
        return true;
    }
    if (tag == "send" || tag == "deliver") {
        ++(tag == "send" ? f.sends : f.delivers);
        return true;
    }
    return false;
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

}  // namespace reck2::oracle
