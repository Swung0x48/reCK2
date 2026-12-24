#include "../../src/classes/access.hpp"
#include "dump.hpp"

namespace ck_load {

std::vector<CKBehaviorLink*> links_of(CKBehaviorIO& port) {
    using reck2::own::Access;
    const reck2::own::Engine& engine = Access::engine(port.GetCKContext());
    std::vector<CKBehaviorLink*> links;
    for (const reck2::program::Ref link : engine.scripts.module.io(Access::id(&port))->links)
        links.push_back(static_cast<CKBehaviorLink*>(engine.object(link)));
    return links;
}

namespace {

// As CKBehavior::ExecuteFunction.
struct Runner final : reck2::own::ScriptRunner {
    void prepare() override {}
    void touched(reck2::program::BehaviorId) override {}
    int run(reck2::program::BehaviorId script, float) override {
        auto* b = static_cast<CKBehavior*>(engine->object(script));
        CKBehaviorContext& c = b->GetCKContext()->m_BehaviorContext;
        c.Behavior = b;
        const int result = b->GetFunction()(c);
        if (!(result & CKBR_ACTIVATENEXTFRAME)) b->ModifyFlags(0, CKBEHAVIOR_ACTIVE);
        return result;
    }
    reck2::own::Engine* engine = nullptr;
} g_runner;

}  // namespace

void run_functions(CKContext& context) {
    g_runner.engine = &reck2::own::Access::engine(&context);
    g_runner.engine->runner = &g_runner;
}

}  // namespace ck_load
