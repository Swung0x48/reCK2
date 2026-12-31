#pragma once

// Who runs scripts for the classes (sdk/ck, src/classes/frame.cpp). The classes keep the rules of a frame: which scripts
// run, when and in what order. What a script does is the runner's: a world with compiled code installs the driver
// (lean/driver.hpp), the trace replay its records.
//
// It is installed in the engine (engine.hpp) before the first frame, belongs to whoever installs it, and outlives every
// frame and call.

#include <cstdint>
#include <span>
#include <vector>

#include "reck2/program/ids.hpp"

namespace reck2::own {

struct Waiting;  // sleepers.hpp

class ScriptRunner {
public:
    // Between two frames (CKBehaviorManager::ScriptsReady): makes the scripts ready that are new or changed. False: there
    // are some their host has to decide about first, and no frame may run.
    virtual bool ready() { return true; }

    // Once in a script phase, after its activation pass and before its first script. No script runs, and the program is
    // as the phase will find it: the time to compile what is new or changed and to pack its state.
    virtual void prepare() = 0;

    // Runs `behavior`, a script or whatever a block executes by itself, for one time step of `delta` milliseconds. What
    // it gives back is CKBehavior::Execute's; whether the behavior stays active is Active in its record. The limit of
    // iterations is CKBehaviorManager::GetBehaviorMaxIteration.
    //
    // What CK does around every call of a block's function is the runner's to do: it sets CKBehaviorContext::Behavior
    // and CKBehaviorManager::m_CurrentBehavior before, and clears the block's Active after a result without
    // CKBR_ACTIVATENEXTFRAME. In CKStats it counts BuildingBlockExecuted and, with the engine's profiling on, adds the
    // function's time to BehaviorCodeExecution. For a host's CKScriptProfile with PerBehavior it calls Ran before every
    // run, of a block or a graph, one that a kernel answers included.
    virtual int run(program::BehaviorId behavior, float delta) = 0;

    // A member of the classes is about to write the scheduler's state of `behavior`: whether it is active or waits for a
    // message, its ports, the countdowns of its links. A runner that keeps some of it elsewhere writes it back now and
    // reads it again later. Not told: ActivateInput, a block's own outputs in its call, a link's SetActivationDelay.
    // Those words have one home, the record, and a runner looks there: at a graph's inputs when it starts, at a block's
    // outputs after its call, at a countdown when its link fires or waits. Told by CKBehavior::Execute: a block that
    // somebody else than its graph runs. Told as well: an output switched while its block is not m_CurrentBehavior, by
    // CKBehavior::ActivateOutput or by the port (CKBehavior::BeforeOutput is the one test), as listeners of the physics
    // do while the world is simulated. Its links fire at the graph's next start, be the block on or off. An empty handle:
    // the state of all behaviors is about to be written, by a snapshot put back (engine_snapshot.hpp), between two
    // frames; everything lies where it lay.
    virtual void touched(program::BehaviorId behavior) = 0;

    // For a snapshot, between two frames: the scripts whose last run left nothing over, as far as the runner knows. It
    // is told them again after touched({}), once exactly the state they had then is back.
    virtual void at_rest(std::vector<program::BehaviorId>& /*scripts*/) const {}
    virtual void put_to_rest(std::span<const program::BehaviorId> /*scripts*/) {}

    // Whether this script, which just ran and stays active, waits for something and has nothing else to do: until then
    // every Execute of it would write nothing but the countdowns named in `waiting`. The phase goes past it then
    // (sleepers.hpp).
    virtual bool waits(program::BehaviorId /*script*/, Waiting& /*waiting*/) { return false; }
    // That many Executes of it were left out, whose countdowns are written down now.
    virtual void slept(program::BehaviorId /*script*/, std::uint64_t /*turns*/) {}

    virtual ~ScriptRunner() = default;
};

}  // namespace reck2::own
