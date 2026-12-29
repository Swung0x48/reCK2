#include "runtime_passes.h"

// Compiled beside this block's kernel in the player.
#ifdef RECK2_PLAYER_RUNTIME
int SetDynamicPositionOfNoCamera(const CKBehaviorContext&);
#endif

namespace reck2::blocks {

const char* RuntimePasses::copy(CKSTRING name) {
    return name ? names_.emplace_back(name).c_str() : nullptr;
}

std::string RuntimePasses::read(const CKBehaviorOptions& options) {
    if (options.count && !options.passes)
        return "Missing pass table";
    for (CKDWORD i = 0; i < options.count; ++i) {
        const auto& p = options.passes[i];
        if (!p.name || !*p.name)
            return "Missing pass name";
        if (p.omitRoot) {
            changes.add({p.name, "left-out", LeaveOut{copy(p.name)}});
            continue;
        }
        if (!p.variant || !*p.variant)
            return "Missing substitute name";
        std::string how = p.variant;
        auto function = p.substitute;
#ifdef RECK2_PLAYER_RUNTIME
        if (!function && p.prototype == CKGUID(0x0fd4755f, 0x7de22dc8) && how == "follows-no-camera")
            function = SetDynamicPositionOfNoCamera;
#endif
        for (CKSTRING graph : p.graphs)
            if (graph)
                how += std::string(" in ") + graph;
        changes.add({p.name, how, StandIn{p.prototype, function, {copy(p.graphs[0]), copy(p.graphs[1])}}});
    }
    return {};
}

}  // namespace reck2::blocks
