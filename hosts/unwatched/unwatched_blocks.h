// Building blocks that only draw or only make a sound, replaced by ones that do nothing, for a host whose picture
// nobody sees and whose sound nobody hears. The scripts still run: every replaced block keeps its ports, fires the same
// outputs in the same frame and goes on, or ends, in the same frame, so the graph around it goes on as before. That holds
// without a target or a needed object too; only the error code is not returned there, and CK2 looks at nothing of a
// block's return value but "again next frame". The table, the reasons and one exception are in unwatched_blocks.cpp.
// The replay tier promises less: only what a TAS is played back for (hosts/README.md).
#pragma once

class CKContext;

namespace unwatched {

// Each keeps the results of the first word for word, except REPLAY.
enum tier {
    AGE,      // particles are born, age and die with the same random draws: every particle block ends in the same frame
    DRAWS,    // the same, but of a particle only what is left of its life is kept
    SKIP,     // AGE, and the root scripts of kSkipped marked for it are not executed (CKBEHAVIOR_SKIPPED), and no frame
              // looks for the 2D entity under the mouse. The differences to AGE: state_exceptions_skip.txt
    REPLAY,   // the ball at every tick, the game's events and the finish, and nothing they do not need: no particles and
              // so none of their random draws, every script of kSkipped left out, the camera does not follow the ball, the
              // contents of pictures and sounds are not read. A skipped script stays active in CK's lists, so the order of
              // the others does not change. Scripts are known by their names, four rows of the table by how the names
              // begin: a custom map that gives such a name to a script the ball needs must not be played in this tier
};

// Call it once per context, before the first file is loaded; blocks loaded later are replaced as they come, copies
// keep the replacement. There is no way back: the state of a context that nobody watches is not one to look at.
void install(CKContext *context, tier wanted);

// How many blocks of the table still run their own function (a check; 0 when everything was replaced).
int missed(CKContext *context);

}  // namespace unwatched
