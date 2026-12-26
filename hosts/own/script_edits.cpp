#include "script_edits.h"

#include <utility>

#include "CKAll.h"
#include "GameConfig.h"
#include "physics/physics_state.hpp"
#include "tas_legacy_edit.hpp"

// The Player's (Hotfix.cpp).
bool EditScript(CKLevel *level, const CGameConfig &config, const char *resolvedFile);

namespace script_edits {
namespace {

using reck2::blocks::Edit;
using reck2::blocks::Outcome;
using Is = Outcome::Is;

constexpr int kLanguage = 1;
constexpr bool kSkipOpening = true;

// The same as in the Player the clients run. Only the language and the skipped opening can be seen in the game; neither
// touches the physics world.
Outcome hotfixes(CKContext &context, const std::string &composition) {
    CGameConfig config;
    config.langId = kLanguage;
    config.skipOpening = kSkipOpening;
    config.applyHotfix = true;
    config.unlockFramerate = false;
    config.unlockWidescreen = false;
    config.unlockHighResolution = false;
    config.debug = false;
    config.rookie = false;
    if (!EditScript(context.GetCurrentLevel(), config, composition.c_str())) return {Is::Refused, "the boot script is not the one the hotfixes are for"};
    return {Is::Applied};
}

// Design 9.10: a generator of its own in every world for the Random blocks in the scripts of the explosions.
Outcome random_block(CKContext &context, const std::function<void(const std::string &)> &say) {
    const int patched = bmmo::physics::install_random_block(&context);
    if (patched < 0) return {Is::Refused, "no \"Random\" prototype is registered"};
    if (patched == 0) return {Is::NotApplicable};
    say("random block: " + std::to_string(patched) + " instances patched");
    return {Is::Applied};
}

Outcome tas_legacy(CKContext &context) {
    if (const int edited = bmmo::sim::apply_tas_legacy_edit(&context); edited != bmmo::sim::TAS_LEGACY_SCRIPTS)
        return {Is::Refused, "only " + std::to_string(edited) + " of the three explosion scripts have a Set Position block"};
    return {Is::Applied};
}

}  // namespace

void add(reck2::blocks::Changes &changes, std::function<void(const std::string &)> say) {
    changes.add({HOTFIXES, "language " + std::to_string(kLanguage) + (kSkipOpening ? " skip-opening" : ""), Edit{Edit::When::Composition, hotfixes}});
    changes.add({RANDOM, "", Edit{Edit::When::File, [say = std::move(say)](CKContext &context, const std::string &) { return random_block(context, say); }}});
    changes.add({LEGACY, "", Edit{Edit::When::Level, [](CKContext &context, const std::string &) { return tas_legacy(context); }}, false});
}

}  // namespace script_edits
