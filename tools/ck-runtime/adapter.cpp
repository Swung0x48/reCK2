#if !defined(RECK2_HOST_API_AVAILABLE) || !RECK2_HOST_API_AVAILABLE
#error "The adapter requires the HostAPI target"
#endif
#include <reck2/CKBehaviorRuntime.h>
#if (RECK2_HOST_API_VERSION >> 16) != 1
#error "The adapter requires version 1"
#endif

#include <cstdio>

namespace {

// Use CK's real active and inactive manager tables. A duplicate belongs to
// the context too, even when RegisterNewManager reports ALREADYPRESENT.
class Sample final : public CKBehaviorRuntimeManager {
public:
    Sample(CKContext* context, CKDWORD version)
        : CKBehaviorRuntimeManager(context, "Sample"), version_(version) {}

    CKBehaviorRuntimeInfo GetRuntimeInfo() const override { return {version_, CKBR_KERNELS, "sample", CK_OK}; }
    CKSTRING GetLastErrorText() const override { return ""; }
    CKERROR Configure(const CKBehaviorOptions&) override { return CKERR_NOTIMPLEMENTED; }
    CKERROR FileReady(CKSTRING) override { return CKERR_NOTIMPLEMENTED; }
    CKERROR AddDirectory(CKSTRING) override { return CKERR_NOTIMPLEMENTED; }
    CKERROR PrintTo(CKSTRING) override { return CKERR_NOTIMPLEMENTED; }
    CKERROR ResolveWaiting(CKBehaviorFallback) override { return CKERR_NOTIMPLEMENTED; }
    CKERROR Visit(CKBehaviorReport, CKBehaviorSink, void*) override { return CKERR_NOTIMPLEMENTED; }
    CKERROR ConfigureDebug(const CKBehaviorDebugOptions&) override { return CKERR_NOTIMPLEMENTED; }

private:
    CKDWORD version_;
};

}  // namespace

bool omit_script(CKContext* ck) {
    auto* runtime = CKGetBehaviorRuntime(ck, CKBR_PASSES);
    if (!runtime || runtime->FileReady("none") == CK_OK) return false;
    char pattern[] = "scr*";
    CKBehaviorPass pass{pattern, nullptr, {}, CKGUID(), nullptr, TRUE};
    CKBehaviorOptions options{};
    if (runtime->GetRuntimeInfo().apiVersion >= 0x00010001u && !CKGetBehaviorRuntime(ck, CKBR_DEBUG) &&
        runtime->ConfigureDebug({}) != CKERR_NOTIMPLEMENTED) return false;
    options.count = 1;
    if (runtime->Configure(options) == CK_OK) return false;
    options.passes = &pass;
    if (runtime->Configure(options) != CK_OK || runtime->Configure(options) == CK_OK) return false;
    pattern[0] = 'X';  // The manager owns a copy, including the terminal wildcard.
    return ck->ClearAll() == CK_OK && runtime->FileReady(nullptr) != CK_OK &&
           runtime->FileReady("none") == CK_OK && runtime->FileReady("none") != CK_OK;
}

bool check_adapter(CKContext* ck, bool expect_runtime) {
    auto* installed = CKGetBehaviorRuntime(ck);
    if (expect_runtime != (installed != nullptr)) return false;
    if (installed) {
        const auto info = installed->GetRuntimeInfo();
        if (!info.runtimeVersion || !*info.runtimeVersion) return false;
        std::printf("runtime %s, interface %08x, features %08x\n", info.runtimeVersion,
                    unsigned(info.apiVersion), unsigned(info.features));
        ck->ActivateManager(installed, FALSE);
    }
    if (CKGetBehaviorRuntime(ck)) return false;
    auto* first = new Sample(ck, 0x00010000u); // old providers still answer ordinary requests
    if (ck->RegisterNewManager(first) != CK_OK || CKGetBehaviorRuntime(ck, CKBR_KERNELS) != first ||
        CKGetBehaviorRuntime(ck, CKBR_KERNELS | CKBR_STATS)) return false;
    auto* other = new Sample(ck, 0x00020000u);
    if (ck->RegisterNewManager(other) != CKERR_ALREADYPRESENT || CKGetBehaviorRuntime(ck) != first) return false;
    ck->ActivateManager(other, TRUE);
    if (ck->GetManagerByGuid(CK_BEHAVIOR_RUNTIME_GUID) != other || CKGetBehaviorRuntime(ck)) return false;
    std::puts("absent, partial, duplicate and incompatible service checks passed");
    return true;
}
