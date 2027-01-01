#include "reck2/own/sleepers.hpp"

#include <algorithm>
#include <cstring>

#include "reck2/own/engine.hpp"

namespace reck2::own {

using program::BehaviorId;

void Sleepers::begin(const void* list, std::size_t objects, bool visit_all) {
    if (visit_all || list != list_ || objects != objects_)
        order_changed();
    ++phase_;
    walking_ = true;
    at(0, 0);
    if (all_ && !visit_all) {
        awake_.assign((objects + 63) / 64, ~std::uint64_t{0});
        all_ = false;
    }
    list_ = list;
    objects_ = objects;
    while (!due_.empty() && due_.front().phase <= phase_) {
        const Due next = due_.front();
        std::pop_heap(due_.begin(), due_.end());
        due_.pop_back();
        if (const Sleeper* const s = find(next.script); s && s->asleep && s->due == next.phase)
            wake(next.script);
    }
}

void Sleepers::ran(BehaviorId script) {
    if (all_)
        return;
    waiting_.clear();
    if (!engine_.runner->waits(script, waiting_))
        return;
    Sleeper& s = add(script);
    s.asleep = true;
    s.message = waiting_.message;
    s.since = phase_;
    s.due = waiting_.turns != 0 ? phase_ + waiting_.turns : 0;
    std::swap(s.counts, waiting_.counts);
    owe(s, true);
    if (s.due != 0) {
        due_.push_back({s.due, script});
        std::push_heap(due_.begin(), due_.end());
    }
    at(place_, index_ + 1);  // its turn in this phase is over
}

void Sleepers::stay(std::size_t place, BehaviorId script) {
    if (!all_ && !asleep(script))
        add(script).place = place;
}

void Sleepers::order_changed() {
    while (count_ != 0)
        wake(sleepers_[count_ - 1]);
    all_ = true;
    asked_ = true;
}

void Sleepers::settle() {
    for (std::size_t i = 0; i < count_; ++i)
        write_down(sleepers_[i]);
}

// Where the walk stands, if it is there already.
Sleepers::Sleeper& Sleepers::add(BehaviorId script) {
    if (script.index >= number_.size())
        number_.resize(std::max<std::size_t>(script.index + 1, number_.size() * 2));
    std::uint32_t& n = number_[script.index];
    if (n == 0) {
        if (count_ == sleepers_.size())
            sleepers_.emplace_back();
        n = static_cast<std::uint32_t>(++count_);
    }
    Sleeper& s = sleepers_[n - 1];
    s.script = script;
    s.place = place_;
    s.index = index_;
    s.asleep = false;
    return s;
}

void Sleepers::remove(Sleeper& s) {
    number_[s.script.index] = 0;
    Sleeper& last = sleepers_[--count_];
    if (&s == &last)
        return;
    number_[last.script.index] = static_cast<std::uint32_t>(&s - sleepers_.data()) + 1;
    std::swap(s, last);
}

void Sleepers::wake_root(BehaviorId behavior) {
    const Sleeper* s = find(behavior);
    if (!s)
        s = find(engine_.scripts.module.root_of(behavior));
    if (s)
        wake(sleepers_[static_cast<std::size_t>(s - sleepers_.data())]);
}

void Sleepers::wake(Sleeper& s) {
    if (s.asleep) {
        owe(s, false);
        write_down(s);
    }
    if (!all_)
        awake_[s.place / 64] |= std::uint64_t{1} << s.place % 64;
    remove(s);
}

// The turns since the last one written down: up to this phase, or to the one before it as long as the walk has not come by.
void Sleepers::write_down(Sleeper& s) {
    if (!s.asleep)
        return;
    const bool passed = !walking_ || s.place < place_ || (s.place == place_ && s.index < index_);
    const std::uint64_t turns = phase_ - (passed ? 0 : 1) - s.since;
    if (turns == 0)
        return;
    s.since += turns;
    for (const Waiting::Count& c : s.counts) {
        if (ParamValue* const v = engine_.scripts.nodes.value(c.value)) {
            std::int32_t left;
            std::memcpy(&left, v->data(), sizeof left);
            left -= static_cast<std::int32_t>(turns);
            std::memcpy(engine_.scripts.nodes.write(*v), &left, sizeof left);
        } else if (Arc* const arc = engine_.scripts.nodes.write(c.link)) {
            arc->down->left = static_cast<std::int16_t>(arc->down->left - static_cast<std::int16_t>(turns));
        }
    }
    if (engine_.runner)
        engine_.runner->slept(s.script, turns);
}

void Sleepers::owe(const Sleeper& s, bool on) {
    for (const Waiting::Count& c : s.counts)
        if (ParamValue* const v = engine_.scripts.nodes.value(c.value))
            v->owed = on;
}

}  // namespace reck2::own
