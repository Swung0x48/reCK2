// What a host needs of the game it runs, and what is left out for the rest (hosts/README.md). The host answers four
// questions before the first file is loaded; every piece of work that can be left out is one row of the table in
// host_needs.cpp, with the needs that keep it. What a host needs stays as in a run that leaves nothing out, to the byte.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "CKAll.h"

namespace host_needs {

// A set of needs: or-ed.
enum need : unsigned {
    PICTURE = 1,
    SOUND = 2,
    CAMERA = 4,   // where the camera is and what it looks at
    RANDOM = 8,   // the shared random sequence: every number the scripts draw from the C library's generator, in its turn
};
constexpr unsigned ALL = PICTURE | SOUND | CAMERA | RANDOM;

using Say = std::function<void(const std::string &line)>;

// "picture+camera", "nothing", or a name for a set; no value: not one.
std::optional<unsigned> read(const std::string &text);
// The set as read() takes it, its needs in the order above.
std::string text(unsigned needs);
// With the needs that these bring along, each said with its reason.
unsigned complete(unsigned needs, const Say &say);

// Leaves out of this context what these needs (a complete set) do not keep. Once per context, before its first file: blocks
// loaded later follow as they come, copies keep what they have. There is no way back. Without RANDOM, `say` also gets a
// line for every script loaded that draws numbers and is not known to do without the shared sequence.
void install(CKContext *context, unsigned needs, Say say);

// Every function that install() can give a block, with a name that is the same in every build: for a snapshot, which cannot
// keep an address. The same function may stand under several names.
std::vector<std::pair<std::string, CKBEHAVIORFCT>> stand_ins();
// The context got its objects from a snapshot and not from a file: later files bring the only new ones.
void loaded(CKContext *context);

// How many blocks of the table still run their own function (a check; 0 when everything was replaced).
int missed(CKContext *context);

}  // namespace host_needs
