#include "runtime.hpp"
#include "runtime_passes.h"

#include "reck2/CKBehaviorRuntime.h"
#include "reck2/blocks/runner.hpp"
#include "../classes/access.hpp"

#ifdef RECK2_PLAYER_RUNTIME
#include <algorithm>
#include "reck2/blocks/shelf.hpp"
#include "runtime_reports.h"
#ifdef RECK2_BEHAVIOR_DEBUG
#include "CKScriptProfile.h"
#endif

void reck2_all_kernels(std::vector<reck2::blocks::Kernel>& out);
#endif

namespace reck2::blocks {
namespace {

#if defined(RECK2_PLAYER_RUNTIME) && defined(RECK2_BEHAVIOR_DEBUG)
// A host may already supply the counted profile, including its snapshot
// boundaries. Otherwise own one, also during the first file's empty clear.
struct RunProfile : CKScriptProfile {
    explicit RunProfile(CKContext& ck) : context(ck) {
        PerBehavior = true;
        context.SetScriptProfile(this);
    }
    ~RunProfile() {
        if (context.GetScriptProfile() == this)
            context.SetScriptProfile(nullptr);
    }
    CKContext& context;
};
#endif

class Runtime final : public CKBehaviorRuntimeManager {
public:
    explicit Runtime(CKContext& context) : CKBehaviorRuntimeManager(&context, "Behavior Runtime") {}

    CKBehaviorRuntimeInfo GetRuntimeInfo() const override {
#ifdef RECK2_PLAYER_RUNTIME
        CKDWORD features = CKBR_PASSES | CKBR_KERNELS | CKBR_LIBRARIES | CKBR_STITCH |
                           CKBR_ASK | CKBR_PRINT | CKBR_STATS | CKBR_TESTS;
#ifdef RECK2_BEHAVIOR_DEBUG
        features |= CKBR_DEBUG;
#endif
        return {RECK2_HOST_API_VERSION, features, "reCK2 " RECK2_RUNTIME_VERSION, CKERR_SCRIPTSWAIT};
#else
        return {RECK2_HOST_API_VERSION, CKBR_PASSES, "reCK2 " RECK2_RUNTIME_VERSION, CK_OK};
#endif
    }

    CKSTRING GetLastErrorText() const override { return error_.c_str(); }

#if defined(RECK2_PLAYER_RUNTIME) && defined(RECK2_BEHAVIOR_DEBUG)
    CKERROR ConfigureDebug(const CKBehaviorDebugOptions& options) override {
        if (passes_ || own::Access::engine(m_Context).runner)
            return fail("Configure debug options before Configure", CKERR_INVALIDOPERATION);
        debug_ = options;
        error_.clear();
        return CK_OK;
    }
#else
    CKERROR ConfigureDebug(const CKBehaviorDebugOptions&) override { return CKERR_NOTIMPLEMENTED; }
#endif

    CKERROR Configure(const CKBehaviorOptions& options) override {
        if (passes_ || own::Access::engine(m_Context).runner)
            return fail("Configure before execution", CKERR_INVALIDOPERATION);
        std::vector<Kernel> all;
#ifdef RECK2_PLAYER_RUNTIME
        switch (options.fallback) {
        case CKBR_INTERPRET: fallback_ = Shelf::Fallback::Interpret; break;
        case CKBR_STITCH_MISSING: fallback_ = Shelf::Fallback::Stitch; break;
        case CKBR_ASK_HOST: fallback_ = Shelf::Fallback::Ask; break;
        default: return fail("Invalid fallback");
        }
        needs_ = options.needs ? options.needs : "";
        // Even without kernel calls the runner uses this catalog to identify functions.
        // Making it also fills the tables that sources keep for their functions: once, for every world.
        static const std::vector<Kernel> made = [] {
            std::vector<Kernel> kernels;
            reck2_all_kernels(kernels);
            return kernels;
        }();
        all = made;
#else
        if (options.kernels || options.fallback != CKBR_INTERPRET || options.leaveEvery || options.faultEvery)
            return fail("Unsupported behavior options", CKERR_NOTIMPLEMENTED);
#endif
        auto passes = std::make_unique<RuntimePasses>();
        if (auto why = passes->read(options); !why.empty())
            return fail(why);
#if defined(RECK2_PLAYER_RUNTIME) && defined(RECK2_BEHAVIOR_DEBUG)
        if (debug_.verifyEvery && !options.kernels)
            return fail("Link checks require kernels");
        std::unique_ptr<RunProfile> profile;
        if (debug_.countRuns) {
            if (!m_Context->GetScriptProfile())
                profile = std::make_unique<RunProfile>(*m_Context);
            else if (!m_Context->GetScriptProfile()->PerBehavior)
                return fail("A timing profile is already attached", CKERR_INVALIDOPERATION);
        }
#endif
        auto runner = make_runner(*m_Context, all, options.kernels != FALSE);
        if (auto why = runner->use_passes(passes->changes); !why.empty())
            return fail(why);
        runner->force_leave_every(options.leaveEvery);
        runner->force_fault_every(options.faultEvery);
#if defined(RECK2_PLAYER_RUNTIME) && defined(RECK2_BEHAVIOR_DEBUG)
        if (debug_.verifyEvery)
            runner->verify_every(debug_.verifyEvery);
        if (debug_.countRuns) {
            profile_ = std::move(profile);
            runs_ = m_Context->GetScriptProfile();
        }
#endif
        runner_ = std::move(runner);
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
#ifdef RECK2_PLAYER_RUNTIME
            shelf_ = std::make_unique<Shelf>(*runner_, needs_, fallback_);
#endif
            loaded_ = true;
        } else {
            passes_->changes.file_loaded(*m_Context);
        }
        return CK_OK;
    }

    CKDWORD GetValidFunctionsMask() override {
        return CKMANAGER_FUNC_PreLoad | CKMANAGER_FUNC_PreClearAll | CKMANAGER_FUNC_OnCKEnd;
    }
    CKERROR PreLoad() override {
        if (runner_)
            started_ = true;
        return CK_OK;
    }
    CKERROR PreClearAll() override {
        // A composition load clears the initial world before opening the first file.
        if (started_ || loaded_)
            reset();
        return CK_OK;
    }
    CKERROR OnCKEnd() override {
        reset();
        return CK_OK;
    }

#ifdef RECK2_PLAYER_RUNTIME
    CKERROR AddDirectory(CKSTRING directory) override { return folder(directory, false); }
    CKERROR PrintTo(CKSTRING directory) override { return folder(directory, true); }

    CKERROR ResolveWaiting(CKBehaviorFallback choice) override {
        if (!shelf_ || !std::ranges::any_of(shelf_->missing(), &Shelf::Missing::waits))
            return fail("No scripts are waiting", CKERR_INVALIDOPERATION);
        if (choice == CKBR_INTERPRET)
            shelf_->interpret();
        else if (choice == CKBR_STITCH_MISSING)
            shelf_->stitch();
        else
            return fail("Expected interpretation or stitching");
        return CK_OK;
    }

    CKERROR Visit(CKBehaviorReport report, CKBehaviorSink sink, void* user) override {
        if (!sink)
            return fail("Missing report sink");
        if (!shelf_)
            return fail("Load the composition before requesting reports", CKERR_INVALIDOPERATION);
#ifdef RECK2_BEHAVIOR_DEBUG
        if (report == CKBR_RUNS) {
            if (!runs_)
                return fail("Run counting was not requested", CKERR_INVALIDOPERATION);
            CKBehaviorRow row{};
            row.metric = "runs";
            for (const auto& [key, count] : runs_->Runs) {
                row.object = key.first;
                row.name = key.second.c_str();
                row.value = count;
                sink(row, user);
            }
            return CK_OK;
        }
#endif
        if (!report_runtime(*runner_, *shelf_, report, sink, user))
            return fail("Unknown report", CKERR_NOTIMPLEMENTED);
        return CK_OK;
    }

private:
    CKERROR folder(CKSTRING directory, bool print) {
        if (!shelf_)
            return fail("Load the composition first", CKERR_INVALIDOPERATION);
        try {
            std::filesystem::path path;
            if (directory)
                path = std::filesystem::path(reinterpret_cast<const char8_t*>(directory));
            if (!(print && !directory) && !path.is_absolute())
                return fail("Expected an absolute path");
            if (print)
                shelf_->print_to(path);
            else
                shelf_->add(path);
            return CK_OK;
        } catch (const std::filesystem::filesystem_error& e) {
            return fail(e.what());
        }
    }
#else
    CKERROR AddDirectory(CKSTRING) override { return CKERR_NOTIMPLEMENTED; }
    CKERROR PrintTo(CKSTRING) override { return CKERR_NOTIMPLEMENTED; }
    CKERROR ResolveWaiting(CKBehaviorFallback) override { return CKERR_NOTIMPLEMENTED; }
    CKERROR Visit(CKBehaviorReport, CKBehaviorSink, void*) override { return CKERR_NOTIMPLEMENTED; }

private:
#endif
    CKERROR fail(const std::string& why, CKERROR code = CKERR_INVALIDPARAMETER) {
        error_ = why;
        return code;
    }

    void reset() {
#ifdef RECK2_PLAYER_RUNTIME
        shelf_.reset();
#endif
        runner_.reset();
#if defined(RECK2_PLAYER_RUNTIME) && defined(RECK2_BEHAVIOR_DEBUG)
        debug_ = {};
        runs_ = nullptr;
        profile_.reset();
#endif
        started_ = false;
        passes_.reset();
        loaded_ = false;
    }

    std::string error_;
    std::unique_ptr<RuntimePasses> passes_;
#if defined(RECK2_PLAYER_RUNTIME) && defined(RECK2_BEHAVIOR_DEBUG)
    CKBehaviorDebugOptions debug_{};
    std::unique_ptr<RunProfile> profile_;
    CKScriptProfile* runs_ = nullptr;
#endif
    std::unique_ptr<GraphRunner> runner_;
#ifdef RECK2_PLAYER_RUNTIME
    std::unique_ptr<Shelf> shelf_;
    std::string needs_;
    Shelf::Fallback fallback_ = Shelf::Fallback::Interpret;
#endif
    bool started_ = false;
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
