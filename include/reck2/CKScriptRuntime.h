// Optional interface for a script runtime in a CK context.
// Use a matching CK SDK for each build. The host never links a provider entry point.
// The GUID fixes the v1 class and record layouts. An incompatible layout needs a new GUID.
#pragma once
#include "CKAll.h"

#define RECK2_HOST_API_VERSION 0x00010000u
#define CK_SCRIPT_RUNTIME_GUID CKGUID(0x6ee2d7ab, 0x1258b4cd)

enum CKScriptFeature : CKDWORD {
    CKSR_PASSES = 1, CKSR_KERNELS = 2, CKSR_LIBRARIES = 4,
    CKSR_STITCH = 8, CKSR_ASK = 16, CKSR_PRINT = 32,
    CKSR_STATS = 64, CKSR_TESTS = 128
};
enum CKScriptFallback : CKDWORD {
    CKSR_INTERPRET, CKSR_STITCH_MISSING, CKSR_ASK_HOST
};
enum CKScriptReport : CKDWORD {
    CKSR_LIBRARY, CKSR_MISSING, CKSR_PRINT_ERROR,
    CKSR_TOTAL, CKSR_SCRIPT, CKSR_STALE
};
enum CKScriptRowFlags : CKDWORD {
    CKSR_PRINTABLE = 1, CKSR_WAITING = 2, CKSR_STITCHED = 4,
    CKSR_AFTER_EDIT = 8
};

// apiVersion is major << 16 | minor. runtimeVersion identifies the engine build.
// waitStatus is meaningful only with CKSR_ASK. Retry Process after resolving a wait.
struct CKScriptRuntimeInfo {
    CKDWORD apiVersion, features;
    CKSTRING runtimeVersion;
    CKERROR waitStatus;
};

// omitRoot: name is a root name or prefix ending in '*'. Otherwise match the
// prototype within either named ancestor (null for unrestricted) and substitute
// a CK function, or select a built-in variant when substitute is null.
struct CKScriptPass {
    CKSTRING name, variant, graphs[2];
    CKGUID prototype;
    CKBEHAVIORFCT substitute;
    CKBOOL omitRoot;
};

// Zero-initialize for ordinary interpretation. Configure once before loading.
// Input strings and arrays are copied. CK functions must outlive the context.
struct CKScriptOptions {
    CKSTRING needs;
    CKScriptFallback fallback;
    CKBOOL kernels;
    const CKScriptPass* passes;
    CKDWORD count;
    CKDWORD leaveEvery, faultEvery; // zero in ordinary use
};

// A report may contain several metrics per name and structure key.
// Rows and their data are borrowed during the call only. Do not reenter CK.
struct CKScriptRow {
    CKSTRING name, reason, metric;
    CK_ID object;
    CKDWORD flags;
    const CKDWORD* key;
    CKDWORD keyWords;
    CKQWORD value;
    double microseconds;
};
typedef void (*CKScriptSink)(const CKScriptRow&, void*);

class CKScriptRuntimeManager : public CKBaseManager {
protected:
    CKScriptRuntimeManager(CKContext* c, CKSTRING name)
        : CKBaseManager(c, CK_SCRIPT_RUNTIME_GUID, name) {}
public:
    virtual CKScriptRuntimeInfo GetRuntimeInfo() const = 0;
    // Borrowed until the next operation. Unsupported calls return CKERR_NOTIMPLEMENTED.
    virtual CKSTRING GetLastErrorText() const = 0;
    virtual CKERROR Configure(const CKScriptOptions& options) = 0;
    // Supply the ordered edit signature after composition edits, null after later files.
    virtual CKERROR FileReady(CKSTRING compositionEdits) = 0;
    // Absolute UTF-8 directories, between frames. PrintTo(nullptr) ends printing.
    virtual CKERROR AddDirectory(CKSTRING directory) = 0;
    virtual CKERROR PrintTo(CKSTRING directory) = 0;
    // Applies to current waits only. Select interpretation or stitching.
    virtual CKERROR ResolveWaiting(CKScriptFallback choice) = 0;
    virtual CKERROR Visit(CKScriptReport report, CKScriptSink sink,
                          void* user) = 0;
};

// Borrowed from this context. Zero features requests discovery alone.
// Failure of the probe leaves an ordinary CK host free to keep playing.
inline CKScriptRuntimeManager* CKGetScriptRuntime(CKContext* context, CKDWORD features = 0) {
    if (!context) return nullptr;
    auto* runtime = static_cast<CKScriptRuntimeManager*>(context->GetManagerByGuid(CK_SCRIPT_RUNTIME_GUID));
    if (!runtime) return nullptr;
    const CKScriptRuntimeInfo info = runtime->GetRuntimeInfo();
    if ((info.apiVersion >> 16) != (RECK2_HOST_API_VERSION >> 16) || info.apiVersion < RECK2_HOST_API_VERSION)
        return nullptr;
    return (info.features & features) == features ? runtime : nullptr;
}
