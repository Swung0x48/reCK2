// Build this source unchanged with either CK SDK. Only the optional adapter
// knows how to discover extensions.
#include "CKAll.h"

#include <cstdio>
#include <cstring>

#ifdef CK_ENABLE_SCRIPT_ADAPTER
bool check_adapter(CKContext* ck, bool expect_runtime);
bool omit_script(CKContext* ck);
#endif

namespace {

int count(const CKBehaviorContext& context) {
    ++*static_cast<int*>(context.Behavior->GetAppData());
    return CKBR_OK;
}

// The host supplies no executor. A successful return from Process alone
// cannot tell whether the active script actually reached its block.
bool play(CKContext& ck, int& calls, int expected = 1) {
    auto* level = static_cast<CKLevel*>(ck.CreateObject(CKCID_LEVEL, "level"));
    if (!level) return false;
    ck.SetCurrentLevel(level);
    auto* owner = static_cast<CKBeObject*>(ck.CreateObject(CKCID_GROUP, "owner"));
    auto* script = static_cast<CKBehavior*>(ck.CreateObject(CKCID_BEHAVIOR, "script"));
    auto* block = static_cast<CKBehavior*>(ck.CreateObject(CKCID_BEHAVIOR, "block"));
    auto* link = static_cast<CKBehaviorLink*>(ck.CreateObject(CKCID_BEHAVIORLINK));
    if (!owner || !script || !block || !link) return false;
    level->AddObject(owner);
    script->SetType(CKBEHAVIORTYPE_SCRIPT);
    script->UseGraph();
    block->UseFunction();
    block->SetAppData(&calls);
    block->SetFunction(count);
    CKBehaviorIO* start = script->CreateInput("start");
    CKBehaviorIO* in = block->CreateInput("in");
    link->SetInitialActivationDelay(0);
    link->SetActivationDelay(0);
    if (!start || !in || owner->AddScript(script) != CK_OK || script->AddSubBehavior(block) != CK_OK ||
        link->SetInBehaviorIO(start) != CK_OK || link->SetOutBehaviorIO(in) != CK_OK ||
        script->AddSubBehaviorLink(link) != CK_OK || ck.Play() != CK_OK)
        return false;
    const int before = calls;
    CKERROR result = ck.Process();
    std::printf("Process returned %d, block calls %d\n", int(result), calls - before);
    return result == CK_OK && calls == before + expected;
}

}  // namespace

int main(int argc, char** argv) {
    if (CKStartUp() != CK_OK) return 1;
    CKContext* ck = nullptr;
    bool ok = CKCreateContext(&ck, nullptr, 0, 0) == CK_OK && ck;
    int calls = 0;
    if (ok) {
        ok = play(*ck, calls) && ck->Reset() == CK_OK && ck->ClearAll() == CK_OK && play(*ck, calls);
#ifdef CK_ENABLE_SCRIPT_ADAPTER
        const bool own = argc == 2 && !std::strcmp(argv[1], "--expect-runtime");
        if (own) {
            ok = ok && ck->Reset() == CK_OK && ck->ClearAll() == CK_OK && omit_script(ck) && play(*ck, calls, 0);
            ok = ok && ck->Reset() == CK_OK && ck->ClearAll() == CK_OK && play(*ck, calls);
        }
        ok = ok && check_adapter(ck, own);
#endif
        if (CKCloseContext(ck) != CK_OK) ok = false;
    }
    CKShutdown();
    if (!ok) std::fputs("CK runtime check failed\n", stderr);
    return ok ? 0 : 1;
}
