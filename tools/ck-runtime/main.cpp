// Build this source unchanged with either CK SDK. Only the optional adapter
// knows how to discover extensions.
#include "CKAll.h"

#include <cstdio>
#include <cstring>

#ifdef CK_ENABLE_SCRIPT_ADAPTER
bool check_adapter(CKContext* ck, bool expect_runtime);
#endif

int main(int argc, char** argv) {
    if (CKStartUp() != CK_OK) return 1;
    CKContext* ck = nullptr;
    bool ok = CKCreateContext(&ck, nullptr, 0, 0) == CK_OK && ck;
    if (ok) {
#ifdef CK_ENABLE_SCRIPT_ADAPTER
        ok = check_adapter(ck, argc == 2 && !std::strcmp(argv[1], "--expect-runtime"));
#endif
        if (CKCloseContext(ck) != CK_OK) ok = false;
    }
    CKShutdown();
    if (!ok) std::fputs("CK runtime check failed\n", stderr);
    return ok ? 0 : 1;
}
