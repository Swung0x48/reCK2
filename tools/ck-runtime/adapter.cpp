#if !defined(RECK2_HOST_API_AVAILABLE) || !RECK2_HOST_API_AVAILABLE
#error "The adapter requires the HostAPI target"
#endif
#include <reck2/CKScriptRuntime.h>
#if (RECK2_HOST_API_VERSION >> 16) != 1
#error "The adapter requires version 1"
#endif

#include <cstdio>

namespace {

// Use CK's real active and inactive manager tables. A duplicate belongs to
// the context too, even when RegisterNewManager reports ALREADYPRESENT.
class Sample final : public CKScriptRuntimeManager {
public:
    Sample(CKContext* context, CKDWORD version)
        : CKScriptRuntimeManager(context, "Sample"), version_(version) {}

    CKScriptRuntimeInfo GetRuntimeInfo() const override { return {version_, CKSR_KERNELS, "sample", CK_OK}; }
    CKSTRING GetLastErrorText() const override { return ""; }
    CKERROR Configure(const CKScriptOptions&) override { return CKERR_NOTIMPLEMENTED; }
    CKERROR FileReady(CKSTRING) override { return CKERR_NOTIMPLEMENTED; }
    CKERROR AddDirectory(CKSTRING) override { return CKERR_NOTIMPLEMENTED; }
    CKERROR PrintTo(CKSTRING) override { return CKERR_NOTIMPLEMENTED; }
    CKERROR ResolveWaiting(CKScriptFallback) override { return CKERR_NOTIMPLEMENTED; }
    CKERROR Visit(CKScriptReport, CKScriptSink, void*) override { return CKERR_NOTIMPLEMENTED; }

private:
    CKDWORD version_;
};

}  // namespace

bool check_adapter(CKContext* ck, bool expect_runtime) {
    auto* installed = CKGetScriptRuntime(ck);
    if (expect_runtime != (installed != nullptr)) return false;
    if (installed) {
        const auto info = installed->GetRuntimeInfo();
        if (!info.runtimeVersion || !*info.runtimeVersion) return false;
        std::printf("runtime %s, interface %08x, features %08x\n", info.runtimeVersion,
                    unsigned(info.apiVersion), unsigned(info.features));
        ck->ActivateManager(installed, FALSE);
    }
    if (CKGetScriptRuntime(ck)) return false;
    auto* first = new Sample(ck, RECK2_HOST_API_VERSION);
    if (ck->RegisterNewManager(first) != CK_OK || CKGetScriptRuntime(ck, CKSR_KERNELS) != first ||
        CKGetScriptRuntime(ck, CKSR_KERNELS | CKSR_STATS)) return false;
    auto* other = new Sample(ck, 0x00020000u);
    if (ck->RegisterNewManager(other) != CKERR_ALREADYPRESENT || CKGetScriptRuntime(ck) != first) return false;
    ck->ActivateManager(other, TRUE);
    if (ck->GetManagerByGuid(CK_SCRIPT_RUNTIME_GUID) != other || CKGetScriptRuntime(ck)) return false;
    std::puts("absent, partial, duplicate and incompatible service checks passed");
    return true;
}
