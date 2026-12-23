// What a host can leave out beyond the stand-ins of unwatched_blocks.h, when nobody sees or hears its context: whole root
// scripts whose every output is a picture or a sound stay active and are never executed, and the font manager no longer
// looks each frame for what lies under the mouse. The objects those scripts write keep the state they were loaded with.
// The scripts and the reasons are in unwatched_skip.cpp.
#pragma once

class CKContext;

namespace unwatched {

// Call it once per context, beside install() and before the first file is loaded; scripts loaded later are marked as they
// come (CKBEHAVIOR_SKIPPED), copies keep the mark. There is no way back.
void skip(CKContext *context);

}  // namespace unwatched
