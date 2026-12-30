// Optional, context-local checkpoints. The GUID fixes the v1 layouts.
#pragma once
#include "CKAll.h"

#define RECK2_SNAPSHOT_API_VERSION 0x00010000u
#define CK_SNAPSHOT_MANAGER_GUID CKGUID(0x39ee8c42, 0x6fb7fd13)

using CKSNAPSHOT = CKQWORD; // zero is invalid

enum CKSnapshotResult : CKDWORD {
    CKSNAPSHOT_OK, CKSNAPSHOT_BUSY, CKSNAPSHOT_REFUSED, CKSNAPSHOT_LOST
};
enum CKSnapshotFlags : CKDWORD { CKSNAPSHOT_VERIFY = 1 };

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
};

class CKSnapshotReader {
public:
    virtual CKDWORD Remaining() const = 0;
    virtual CKBOOL Read(void* data, CKDWORD bytes) = 0;
};

// Owned by the registering manager. Return null on success, otherwise a
// borrowed error string. Check must consume the same section as Load.
// Owns covers the parameter's value and everything reachable through it.
class CKSnapshotSupport {
public:
    virtual CKBOOL Owns(CKParameter* parameter) const { return FALSE; }
    virtual CKSTRING Save(CKSnapshotWriter& out) const = 0;
    virtual CKSTRING Check(CKSnapshotReader& in) const = 0;
    virtual CKSTRING Load(CKSnapshotReader& in) = 0;
    virtual void Loaded() {}
};

class CKSnapshotManager : public CKBaseManager {
protected:
    explicit CKSnapshotManager(CKContext* context)
        : CKBaseManager(context, CK_SNAPSHOT_MANAGER_GUID, "Snapshot Manager") {}

public:
    virtual CKDWORD GetVersion() const = 0;
    virtual void GetCapabilities(CKSnapshotSink sink, void* user) const = 0;
    virtual CKSnapshotResult FindUnsupported(CKSnapshotSink sink, void* user) = 0;
    // Null support explicitly declares a manager with no state to restore.
    virtual CKSnapshotResult AddSupport(CKBaseManager* owner, CKSnapshotSupport* support) = 0;

    // Call between frames, on the context thread. Save returns zero on failure.
    virtual CKSNAPSHOT Save(CKSnapshotResult* result = nullptr) = 0;
    virtual CKSnapshotResult Check(CKSNAPSHOT snapshot) = 0;
    virtual CKSnapshotResult Load(CKSNAPSHOT snapshot, CKDWORD flags = 0) = 0;
    virtual CKSnapshotResult Free(CKSNAPSHOT snapshot) = 0;
    virtual CKQWORD GetSize(CKSNAPSHOT snapshot) = 0;
    // FALSE for a difference or invalid number. GetLastErrorText says where.
    virtual CKBOOL Compare(CKSNAPSHOT a, CKSNAPSHOT b) = 0;
    virtual CKSTRING GetLastErrorText() const = 0;
};

inline CKSnapshotManager* CKGetSnapshotManager(CKContext* context) {
    if (!context) return nullptr;
    auto* manager = static_cast<CKSnapshotManager*>(context->GetManagerByGuid(CK_SNAPSHOT_MANAGER_GUID));
    if (!manager) return nullptr;
    const CKDWORD version = manager->GetVersion();
    return (version >> 16) == (RECK2_SNAPSHOT_API_VERSION >> 16) && version >= RECK2_SNAPSHOT_API_VERSION
        ? manager : nullptr;
}
