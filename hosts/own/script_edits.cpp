#include "script_edits.h"

#include <memory>
#include <utility>

#include "CKAll.h"
#include "CKNewObjects.h"
#include "headless_engine.hpp"
#include "physics/physics_state.hpp"
#include "tas_legacy_edit.hpp"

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
    if (!bmmo::sim::headless_engine::apply_player_edits(context, composition.c_str(), kLanguage, kSkipOpening))
        return {Is::Refused, "EditScript did not make all of them"};
    return {Is::Applied};
}

// Design 9.10: a generator of its own in every world for the Random blocks in the scripts of the explosions.
Outcome random_block(CKContext &context, CKNewObjects &scripts, const std::function<void(const std::string &)> &say) {
    const int patched = bmmo::physics::install_random_block(&context, &scripts);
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
    changes.add({RANDOM, "", Edit{Edit::When::File, [say = std::move(say), scripts = CKNewObjects(CKCID_BEHAVIOR)](CKContext &context, const std::string &) mutable {
        return random_block(context, scripts, say);
    }}});
    changes.add({LEGACY, "", Edit{Edit::When::Level, [](CKContext &context, const std::string &) { return tas_legacy(context); }}, false});
}

reck2::blocks::Changes &attach(bmmo::sim::headless_engine &engine) {
    auto table = std::make_shared<reck2::blocks::Changes>();
    add(*table, [&engine](const std::string &line) { engine.log(line); });
    engine.set_load_handler([table](CKContext &ck, const char *file) {
        return file ? table->composition_loaded(ck, file) : table->file_loaded(ck);
    });
    return *table;
}

std::vector<std::string> lists_out_of_order(CKContext &context) {
    std::vector<std::string> lines;
    for (const CK_CLASSID cid : {CKCID_BEHAVIOR, CKCID_PARAMETEROUT, CKCID_PARAMETERLOCAL})
        if (!CKNewObjects::IsInOrder(&context, cid))
            lines.push_back(std::string("the list of the class ") + CKClassIDToString(cid) + " is not in the order its objects were made");
    return lines;
}

}  // namespace script_edits
