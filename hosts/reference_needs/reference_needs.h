// Building blocks that only draw or only make a sound, replaced by ones that do nothing, for a host whose picture
// nobody sees and whose sound nobody hears. The scripts still run: every replaced block keeps its ports, fires the same
// outputs in the same frame and goes on, or ends, in the same frame, so the graph around it goes on as before. That holds
// without a target or a needed object too; only the error code is not returned there, and CK2 looks at nothing of a
// block's return value but "again next frame". The table, the reasons and one exception are in reference_needs.cpp.
// These are the CK2 reference player's stand-ins for --needs timeline and --needs replay (hosts/README.md).
#pragma once

class CKContext;

namespace reference_needs {

// Without `replay` every result stays, word for word: particles are born, age and die with the same random draws, so every
// particle block ends in the same frame. Two root scripts are not executed (CKBEHAVIOR_SKIPPED), and no frame looks for the
// 2D entity under the mouse. What differs in the engine's state: state_exceptions.txt.
//
// With it: the ball at every tick, the game's events and the finish, and nothing they do not need. No particles and so none
// of their random draws, every script of kSkipped left out, the camera does not follow the ball, the contents of pictures
// and sounds are not read. A skipped script stays active in CK's lists, so the order of the others does not change. Scripts
// are known by their names, four rows of the table by how the names begin: a custom map that gives such a name to a script
// the ball needs must not be played this way.
//
// Call it once per context, before the first file is loaded; blocks loaded later are replaced as they come, copies
// keep the replacement. There is no way back.
void install(CKContext *context, bool replay);

// How many blocks of the table still run their own function (a check; 0 when everything was replaced).
int missed(CKContext *context);

}  // namespace reference_needs
