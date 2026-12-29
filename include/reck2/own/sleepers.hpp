#pragma once

// Which scripts the script phase visits (src/classes/frame.cpp). A script that waits for one thing and has nothing else
// to do sleeps: the phase goes past it, and nothing of it is touched until it is woken.
//
// - Beside the list of the active objects (CKBehaviorManager::m_BeObjects) lies one bit per place: 1, the object is
//   visited. The phase takes the set bits from low to high, always as they are now: a script woken at a later place still
//   runs in this phase, one at an earlier place in the next. An object's bit goes off when none of its scripts would run.
// - A script goes to sleep after a run of its own in the phase, when who runs it finds that it only waits
//   (ScriptRunner::waits). It waits for a message to its owner, for a number of turns, or for both. A turn is a phase that
//   would have run it.
// - Waking is always right and costs one run that does nothing; a wake that is left out is a wrong game. So whoever writes
//   anything of a script says so: Engine::touched, an edit, a flag, an input, a message delivered to the owner.
// - A countdown stands still while its script sleeps. Whoever may look at it gets it first: settle() writes all of them
//   down by the turns that have passed, wake() those of one script.
// - What moves the places, the list or an object's scripts, wakes everybody (order_changed): until the next phase the walk
//   is the plain one, by position.
//
// The public list can be written by a host. begin() sees another length or another buffer; a host that puts other objects
// into the same places says so with CKBehaviorManager::SortObjects.

#include <bit>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "reck2/program/ids.hpp"

namespace reck2::own {

struct Engine;

// What a script waits for that has nothing else to do.
struct Waiting {
    // A number that goes down by one a turn: a value of 32 bits, or a link's countdown.
    struct Count {
        program::ParamId value;
        program::LinkId link;  // if there is no value
    };

    bool message = false;     // one to its owner
    std::uint64_t turns = 0;  // the next Execute that does something is the turns-th from now; 0: it counts none
    std::vector<Count> counts;

    void clear() {
        message = false;
        turns = 0;
        counts.clear();
    }
    void count(const Count& what, std::uint64_t left) {
        counts.push_back(what);
        turns = turns == 0 || left < turns ? left : turns;
    }
};

class Sleepers {
public:
    explicit Sleepers(Engine& engine) : engine_(engine) {}

    // ---- the phase

    // A phase begins, its activation pass still to come: what is due in it is woken. `list`: the buffer of `objects`
    // active ones. visit_all: nobody sleeps through this phase or falls asleep in it.
    void begin(const void* list, std::size_t objects, bool visit_all);
    // Whether anything was asked for a script (ActivateNextFrame and the like) since this was called last.
    bool take_asked() { return std::exchange(asked_, false); }
    // The next place from `place` on that is visited; it may lie behind the list's end.
    std::size_t next(std::size_t place) const {
        if (all_)
            return place;
        std::size_t w = place / 64;
        if (w >= awake_.size())
            return place;
        for (std::uint64_t bits = awake_[w] & ~std::uint64_t{0} << place % 64;; bits = awake_[w]) {
            if (bits != 0)
                return w * 64 + static_cast<std::size_t>(std::countr_zero(bits));
            if (++w == awake_.size())
                return w * 64;
        }
    }
    // The walk stands at script `index` of the object at `place`.
    void at(std::size_t place, std::size_t index) {
        place_ = place;
        index_ = index;
    }
    bool asleep(program::BehaviorId script) const {
        const Sleeper* const s = find(script);
        return s && s->asleep;
    }
    // The script the walk stands at just ran, and may be gone since: it sleeps if it only waits.
    void ran(program::BehaviorId script);
    // The object at this place is not visited again before one of its scripts is woken, none of which would run. They are
    // said first, each by stay(): one that is off or skipped is woken like one that sleeps.
    void stay(std::size_t place, program::BehaviorId script);
    void leave_out(std::size_t place) {
        if (!all_)
            awake_[place / 64] &= ~(std::uint64_t{1} << place % 64);
    }
    void end() { walking_ = false; }

    // ---- everybody else

    // The script with this behavior in it is visited again.
    void wake(program::BehaviorId behavior) {
        if (count_ != 0)
            wake_root(behavior);
    }
    // Execute already knows this is a root. A missing entry ends the lookup.
    void wake_script(program::BehaviorId script) {
        if (const Sleeper* const s = count_ ? find(script) : nullptr)
            wake(sleepers_[static_cast<std::size_t>(s - sleepers_.data())]);
    }
    // A message was delivered to the script's owner.
    void wake_for_message(program::BehaviorId script) {
        if (const Sleeper* const s = count_ != 0 ? find(script) : nullptr; s && s->message)
            wake(script);
    }
    // The places of the scripts are others now, or everything may be.
    void order_changed();
    // Something is asked for a script, for the next activation pass.
    void ask() { asked_ = true; }
    // Every countdown says what it would if nobody slept.
    void settle();

private:
    struct Sleeper {
        program::BehaviorId script;
        std::size_t place = 0;
        std::size_t index = 0;
        std::uint64_t since = 0;  // the phase of its last turn that is written down
        std::uint64_t due = 0;    // the phase to wake it in; 0: none
        bool asleep = false;      // else it would not run, and is here because its object is left out
        bool message = false;
        std::vector<Waiting::Count> counts;
    };
    struct Due {
        std::uint64_t phase;
        program::BehaviorId script;
        bool operator<(const Due& o) const { return phase > o.phase; }  // the earliest on top of the heap
    };

    const Sleeper* find(program::BehaviorId script) const {
        const std::uint32_t n = script.index < number_.size() ? number_[script.index] : 0;
        return n != 0 && sleepers_[n - 1].script == script ? &sleepers_[n - 1] : nullptr;
    }
    Sleeper& add(program::BehaviorId script);
    void remove(Sleeper& sleeper);
    void wake_root(program::BehaviorId behavior);
    void wake(Sleeper& sleeper);
    void write_down(Sleeper& sleeper);
    void owe(const Sleeper& sleeper, bool on);

    Engine& engine_;
    Waiting waiting_;                   // of ran()
    std::vector<std::uint64_t> awake_;  // a bit per place
    bool all_ = true;                   // whatever they say
    bool asked_ = true;
    const void* list_ = nullptr;  // as begin() saw it last
    std::size_t objects_ = 0;

    std::uint64_t phase_ = 0;
    bool walking_ = false;  // else the phase is over
    std::size_t place_ = 0, index_ = 0;

    // The first count_ are there; the others keep their memory for the next.
    std::vector<Sleeper> sleepers_;
    std::size_t count_ = 0;
    std::vector<std::uint32_t> number_;  // by entry number of the script: which of them, from 1; 0: none
    std::vector<Due> due_;               // a heap; one whose script was woken meanwhile means nothing
};

}  // namespace reck2::own
