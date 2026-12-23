// Building blocks that only draw or only make a sound, replaced by ones that do nothing, for a host whose picture
// nobody sees and whose sound nobody hears. The scripts still run: every replaced block keeps its ports, fires the same
// outputs in the same frame and goes on, or ends, in the same frame, so the graph around it goes on as before. That holds
// without a target or a needed object too; only the error code is not returned there, and CK2 looks at nothing of a
// block's return value but "again next frame". The table, the reasons and one exception are in unwatched_blocks.cpp.
#pragma once

class CKContext;

namespace unwatched {

enum particles {
    PARTICLES_AGE,      // born, age and die with the same random draws: every particle block ends in the same frame
    PARTICLES_DRAWS,    // the same, but of a particle only what is left of its life is kept
    PARTICLES_NONE,     // none are born: no random draws, a block switched off ends in that frame
};

// Call it once per context, before the first file is loaded; blocks loaded later are replaced as they come, copies
// keep the replacement. There is no way back: the state of a context that nobody watches is not one to look at.
void install(CKContext *context, particles mode);

// After install, before the first file, with any kind of particles: the root scripts of kSkipped, which only draw or sound,
// are not executed at all (CKBEHAVIOR_SKIPPED), and no frame looks for the 2D entity under the mouse. They stay active in
// CK's lists, so the order of the others does not change. The differences this makes to install alone are in
// state_exceptions_skip.txt.
void skip(CKContext *context);

// How many blocks of the table still run their own function (a check; 0 when everything was replaced).
int missed(CKContext *context);

}  // namespace unwatched
