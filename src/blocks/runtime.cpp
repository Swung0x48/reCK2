#include "runtime.hpp"
#include "runtime_passes.h"

#include "reck2/CKBehaviorRuntime.h"
#include "reck2/blocks/runner.hpp"
#include "../classes/access.hpp"

namespace reck2::blocks {
namespace {

class Runtime final : public CKBehaviorRuntimeManager {
public:
    explicit Runtime(CKContext& context) : CKBehaviorRuntimeManager(&context, "Behavior Runtime") {}

    CKBehaviorRuntimeInfo GetRuntimeInfo() const override {
        return {RECK2_HOST_API_VERSION, CKBR_PASSES, "reCK2 " RECK2_RUNTIME_VERSION, CK_OK};
    }

    CKSTRING GetLastErrorText() const override { return error_.c_str(); }

    CKERROR Configure(const CKBehaviorOptions& options) override {
        if (passes_)
            return fail("Already configured", CKERR_INVALIDOPERATION);
        if (options.kernels || options.fallback != CKBR_INTERPRET || options.leaveEvery || options.faultEvery)
            return fail("Unsupported behavior options", CKERR_NOTIMPLEMENTED);
        auto passes = std::make_unique<RuntimePasses>();
        if (auto why = passes->read(options); !why.empty())
            return fail(why);
        auto* installed = own::Access::engine(m_Context).runner;
        auto* runner = dynamic_cast<GraphRunner*>(installed);
        if (!installed)
            runner = (runner_ = make_runner(*m_Context, {}, false)).get();
        if (!runner)
            return fail("Another executor is installed", CKERR_INVALIDOPERATION);
        if (auto why = runner->use_passes(passes->changes); !why.empty()) {
            runner_.reset();
            return fail(why);
        }
        passes_ = std::move(passes);
        error_.clear();
        return CK_OK;
    }

    CKERROR FileReady(CKSTRING edits) override {
        if (!passes_ || loaded_ == (edits != nullptr))
            return fail("Expected the composition first, then later files", CKERR_INVALIDOPERATION);
        if (!loaded_) {
            if (!*edits)
                return fail("Use none for an empty edit list");
            passes_->changes.host_edits(edits);
            passes_->changes.composition_loaded(*m_Context, {});
            loaded_ = true;
        } else {
            passes_->changes.file_loaded(*m_Context);
        }
        return CK_OK;
    }

    CKDWORD GetValidFunctionsMask() override { return CKMANAGER_FUNC_PreClearAll | CKMANAGER_FUNC_OnCKEnd; }
    CKERROR PreClearAll() override {
        // A composition load clears the initial world before opening the first file.
        if (loaded_)
            reset();
        return CK_OK;
    }
    CKERROR OnCKEnd() override {
        reset();
        return CK_OK;
    }

    CKERROR AddDirectory(CKSTRING) override { return CKERR_NOTIMPLEMENTED; }
    CKERROR PrintTo(CKSTRING) override { return CKERR_NOTIMPLEMENTED; }
    CKERROR ResolveWaiting(CKBehaviorFallback) override { return CKERR_NOTIMPLEMENTED; }
    CKERROR Visit(CKBehaviorReport, CKBehaviorSink, void*) override { return CKERR_NOTIMPLEMENTED; }

private:
    CKERROR fail(const std::string& why, CKERROR code = CKERR_INVALIDPARAMETER) {
        error_ = why;
        return code;
    }

    void reset() {
        runner_.reset();
        passes_.reset();
        loaded_ = false;
    }

    std::string error_;
    std::unique_ptr<RuntimePasses> passes_;
    std::unique_ptr<GraphRunner> runner_;
    bool loaded_ = false;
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
