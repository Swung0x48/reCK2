// Optional interface for a behavior runtime in a CK context.
// Use a matching CK SDK for each build. The host never links a provider entry point.
// The GUID fixes the v1 class and record layouts. An incompatible layout needs a new GUID.
#pragma once
#include "CKAll.h"

#define RECK2_HOST_API_VERSION 0x00010001u
#define CK_BEHAVIOR_RUNTIME_GUID CKGUID(0x6ee2d7ab, 0x1258b4cd)

enum CKBehaviorFeature : CKDWORD {
    CKBR_PASSES = 1, CKBR_KERNELS = 2, CKBR_LIBRARIES = 4,
    CKBR_STITCH = 8, CKBR_ASK = 16, CKBR_PRINT = 32,
    CKBR_STATS = 64, CKBR_TESTS = 128, CKBR_DEBUG = 256
};
enum CKBehaviorFallback : CKDWORD {
    CKBR_INTERPRET, CKBR_STITCH_MISSING, CKBR_ASK_HOST,
    CKBR_DEBUG_CONFIG = 0x10000u // reserved for CKBehaviorDebugOptions in Configure
};
enum CKBehaviorReport : CKDWORD {
    CKBR_LIBRARY, CKBR_MISSING, CKBR_PRINT_ERROR,
    CKBR_TOTAL, CKBR_SCRIPT, CKBR_STALE, CKBR_RUNS
};
enum CKBehaviorRowFlags : CKDWORD {
    CKBR_PRINTABLE = 1, CKBR_WAITING = 2, CKBR_STITCHED = 4,
    CKBR_AFTER_EDIT = 8
};

// apiVersion is major << 16 | minor. runtimeVersion identifies the engine build.
// waitStatus is meaningful only with CKBR_ASK. Retry Process after resolving a wait.
struct CKBehaviorRuntimeInfo {
    CKDWORD apiVersion, features;
    CKSTRING runtimeVersion;
    CKERROR waitStatus;
};

// omitRoot: name is a root name or prefix ending in '*'. Otherwise match the
// prototype within either named ancestor (null for unrestricted) and substitute
// a CK function, or select a built-in variant when substitute is null.
struct CKBehaviorPass {
    CKSTRING name, variant, graphs[2];
    CKGUID prototype;
    CKBEHAVIORFCT substitute;
    CKBOOL omitRoot;
};

// Zero-initialize for ordinary interpretation. Configure once before loading.
// Input strings and arrays are copied. CK functions must outlive the context.
struct CKBehaviorOptions {
    CKSTRING needs;
    CKBehaviorFallback fallback;
    CKBOOL kernels;
    const CKBehaviorPass* passes;
    CKDWORD count;
    CKDWORD leaveEvery, faultEvery; // zero in ordinary use
};

// With CKBR_DEBUG only. Pass directly to Configure by reference. Never slice
// the tagged object or set CKBR_DEBUG_CONFIG on a plain v1.0 record.
struct CKBehaviorDebugOptions final : CKBehaviorOptions {
    explicit CKBehaviorDebugOptions(const CKBehaviorOptions& base)
        : CKBehaviorOptions(base), policy(base.fallback) { fallback = CKBR_DEBUG_CONFIG; }
    CKBehaviorFallback policy;
    CKDWORD verifyEvery = 0; // check live kernel tables every N outer graph returns
    CKBOOL countRuns = FALSE;
};

// A report may contain several metrics per name and structure key.
// Rows and their data are borrowed during the call only. Do not reenter CK.
// Library: one "scripts" row per file, reason empty on success.
// Missing/print error: "script" starts an entry. Its "operations" (with
// microseconds), "bytes", "by_call" or "not_stitched" rows follow it.
// Total and script: one count per metric, script counts split at the first
// edit. Stale: one object per invalid link table. Runs: a count per object
// ID and name at entry, including logical turns asleep. See docs/host-runtime.md.
struct CKBehaviorRow {
    CKSTRING name, reason, metric;
    CK_ID object;
    CKDWORD flags;
    const CKDWORD* key;
    CKDWORD keyWords;
    CKQWORD value;
    double microseconds;
};
typedef void (*CKBehaviorSink)(const CKBehaviorRow&, void*);

class CKBehaviorRuntimeManager : public CKBaseManager {
protected:
    CKBehaviorRuntimeManager(CKContext* c, CKSTRING name)
        : CKBaseManager(c, CK_BEHAVIOR_RUNTIME_GUID, name) {}
public:
    virtual CKBehaviorRuntimeInfo GetRuntimeInfo() const = 0;
    // Borrowed until the next operation. Unsupported calls return CKERR_NOTIMPLEMENTED.
    virtual CKSTRING GetLastErrorText() const = 0;
    virtual CKERROR Configure(const CKBehaviorOptions& options) = 0;
    // Supply the ordered edit signature after composition edits, null after later files.
    virtual CKERROR FileReady(CKSTRING compositionEdits) = 0;
    // Absolute UTF-8 directories, between frames. PrintTo(nullptr) ends printing.
    virtual CKERROR AddDirectory(CKSTRING directory) = 0;
    virtual CKERROR PrintTo(CKSTRING directory) = 0;
    // Applies to current waits only. Select interpretation or stitching.
    virtual CKERROR ResolveWaiting(CKBehaviorFallback choice) = 0;
    virtual CKERROR Visit(CKBehaviorReport report, CKBehaviorSink sink,
                          void* user) = 0;
};

// Borrowed from this context. Zero features requests discovery alone.
// Failure of the probe leaves an ordinary CK host free to keep playing.
inline CKBehaviorRuntimeManager* CKGetBehaviorRuntime(CKContext* context, CKDWORD features = 0) {
    if (!context) return nullptr;
    auto* runtime = static_cast<CKBehaviorRuntimeManager*>(context->GetManagerByGuid(CK_BEHAVIOR_RUNTIME_GUID));
    if (!runtime) return nullptr;
    const CKBehaviorRuntimeInfo info = runtime->GetRuntimeInfo();
    const CKDWORD minimum = (features & CKBR_DEBUG) ? 0x00010001u : 0x00010000u;
    if ((info.apiVersion >> 16) != (RECK2_HOST_API_VERSION >> 16) || info.apiVersion < minimum)
        return nullptr;
    return (info.features & features) == features ? runtime : nullptr;
}
