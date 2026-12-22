// Building blocks that only draw or only make a sound, replaced by ones that do nothing, for a host whose picture
// nobody sees and whose sound nobody hears. The scripts still run: every replaced block keeps its ports, fires the same
// outputs in the same frame and returns the same value, so the graph around it goes on as before. The table and the
// reasons are in unwatched_blocks.cpp.
#pragma once

class CKContext;

namespace unwatched {

enum particles {
    PARTICLES_AGE,      // born, age and die with the same random draws: every particle block ends in the same frame
    PARTICLES_NONE,     // none are born: no random draws, a block switched off ends in that frame
};

// Call it once per context, before the first file is loaded; blocks loaded later are replaced as they come, copies
// keep the replacement. There is no way back: the state of a context that nobody watches is not one to look at.
void install(CKContext *context, particles mode);

// How many blocks of the table still run their own function (a check; 0 when everything was replaced).
int missed(CKContext *context);

}  // namespace unwatched
