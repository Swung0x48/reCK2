// Optional, context-local checkpoints.
#pragma once
#include "CKAll.h"

#define RECK2_SNAPSHOT_API_VERSION 0x00010002u

using CKSNAPSHOT = CKQWORD; // zero is invalid

enum CKSnapshotResult : CKDWORD {
    CKSNAPSHOT_OK, CKSNAPSHOT_BUSY, CKSNAPSHOT_REFUSED, CKSNAPSHOT_LOST
};
enum CKSnapshotFlags : CKDWORD {
    CKSNAPSHOT_VERIFY = 1,    // Load: capture again and compare
    CKSNAPSHOT_ANY_LIFE = 2   // Compare: accept another object under the same ID when everything else is equal
};

// All rows and their strings are borrowed during the call. Do not reenter CK.
struct CKSnapshotRow {
    CKSTRING aspect;
    CKBOOL supported;
    CKSTRING reason;
    CKObject* object;
    CKBaseManager* manager;
};
using CKSnapshotSink = void (*)(const CKSnapshotRow&, void*);

class CKSnapshotWriter {
public:
    virtual CKBOOL Write(const void* data, CKDWORD bytes) = 0;
    // Since 1.1. Another number after every edit of the context's behaviors: a behavior, link or parameter created,
    // deleted, loaded or edited, a prototype or function set. Never zero. Values and activation do not count. A support
    // can keep the list of its blocks while the number stays.
    virtual CKQWORD GetBehaviorVersion() const = 0;
};

class CKSnapshotReader {
public:
    virtual CKDWORD Remaining() const = 0;
    virtual CKBOOL Read(void* data, CKDWORD bytes) = 0;
    // Since 1.2. The number of CKSnapshotWriter now, or zero: not known. A list kept since a save with the same number
    // serves here too.
    virtual CKQWORD GetBehaviorVersion() const { return 0; }
    // Since 1.2. A Load says so if it wrote nothing but state of its own and the parameters it owns. When all of them
    // do, CK's own records are not put back a second time after them.
    virtual void OwnStateOnly() {}
};

// Owned by the registering manager. Return null on success, otherwise a
// borrowed error string. Check must consume the same section as Load.
// Owns covers the parameter's value and everything reachable through it. The answer depends only on what the parameter
// is and where it belongs, never on its value: it is asked again after an edit of the behaviors.
class CKSnapshotSupport {
public:
    virtual CKBOOL Owns(CKParameter* parameter) const { return FALSE; }
    virtual CKSTRING Save(CKSnapshotWriter& out) const = 0;
    virtual CKSTRING Check(CKSnapshotReader& in) const = 0;
    virtual CKSTRING Load(CKSnapshotReader& in) = 0;
    virtual void Loaded() {}
};

class CKSnapshotManager {
protected:
    ~CKSnapshotManager() = default;

public:
    virtual CKDWORD GetVersion() const = 0;
    virtual void GetCapabilities(CKSnapshotSink sink, void* user) const = 0;
    virtual CKSnapshotResult FindUnsupported(CKSnapshotSink sink, void* user) = 0;
    // Null support explicitly declares a manager with no state to restore.
    // Null owner declares the state of the host itself, once. It owns no parameters and outlives this service.
    virtual CKSnapshotResult AddSupport(CKBaseManager* owner, CKSnapshotSupport* support) = 0;

    // Call between frames, on the context thread. Save returns zero on failure.
    virtual CKSNAPSHOT Save(CKSnapshotResult* result = nullptr) = 0;
    virtual CKSnapshotResult Check(CKSNAPSHOT snapshot) = 0;
    virtual CKSnapshotResult Load(CKSNAPSHOT snapshot, CKDWORD flags = 0) = 0;
    virtual CKSnapshotResult Free(CKSNAPSHOT snapshot) = 0;
    virtual CKQWORD GetSize(CKSNAPSHOT snapshot) = 0;
    // FALSE for a difference or invalid number. GetLastErrorText says where.
    // Two runs of the same frames create their objects anew: compare those with CKSNAPSHOT_ANY_LIFE.
    virtual CKBOOL Compare(CKSNAPSHOT a, CKSNAPSHOT b, CKDWORD flags = 0) = 0;
    virtual CKSTRING GetLastErrorText() const = 0;
};

// The host owns one service per reCK2 world. Pass the same needs string
// as for script execution (null requests all outputs). Destroy the service
// before closing the context. Both calls run on the context thread.
extern "C" CKSnapshotManager* CKCreateSnapshotManager(CKContext* context, const char* needs);
extern "C" void CKDestroySnapshotManager(CKSnapshotManager* manager);
