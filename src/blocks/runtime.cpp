#include "runtime.hpp"

#include "reck2/CKBehaviorRuntime.h"
#include "reck2/blocks/runner.hpp"
#include "../classes/access.hpp"

namespace reck2::blocks {
namespace {

// The first provider exposes discovery and ordinary execution. The existing
// batch player still sets up compiled code itself. Advertise a feature only
// when a caller can use it entirely through this interface.
class Runtime final : public CKBehaviorRuntimeManager {
public:
    explicit Runtime(CKContext& context) : CKBehaviorRuntimeManager(&context, "Behavior Runtime") {}

    CKBehaviorRuntimeInfo GetRuntimeInfo() const override {
        return {RECK2_HOST_API_VERSION, 0, "reCK2 " RECK2_RUNTIME_VERSION, CK_OK};
    }

    CKSTRING GetLastErrorText() const override { return "Optional script services are unavailable"; }
    CKERROR Configure(const CKBehaviorOptions&) override { return CKERR_NOTIMPLEMENTED; }
    CKERROR FileReady(CKSTRING) override { return CKERR_NOTIMPLEMENTED; }
    CKERROR AddDirectory(CKSTRING) override { return CKERR_NOTIMPLEMENTED; }
    CKERROR PrintTo(CKSTRING) override { return CKERR_NOTIMPLEMENTED; }
    CKERROR ResolveWaiting(CKBehaviorFallback) override { return CKERR_NOTIMPLEMENTED; }
    CKERROR Visit(CKBehaviorReport, CKBehaviorSink, void*) override { return CKERR_NOTIMPLEMENTED; }
};

}  // namespace

void register_runtime(CKContext& context) {
    context.RegisterNewManager(new Runtime(context));
}

void install_interpreter(CKContext& context) {
    // The ordinary driver without kernels, passes, printed code or stitching.
    // GraphRunner installs itself and unwatches the module at destruction.
    own::Access::engine(&context).interpreter = make_runner(context, {}, false);
}

}  // namespace reck2::blocks
