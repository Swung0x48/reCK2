// The public part follows include/CKBehaviorIO.h of doyaGu's CK2 (https://github.com/doyaGu/CK2, Apache License
// 2.0), at Swung0x48/CK2 50fb908; this file stays under that license. Changed by reCK2: comments shortened, private
// part and inline bodies its own; whether the port is active is in the record of its behavior, the rest in the
// program module.
#ifndef CKBEHAVIORIO_H
#define CKBEHAVIORIO_H

#include "CKObject.h"

#include <reck2/own/record.hpp>
#include <reck2/program/ids.hpp>

namespace reck2::program {
struct Io;
}
namespace reck2::own {
struct Access;
struct Engine;
}

class CKBehaviorIO : public CKObject
{
public:
    void SetType(int Type);
    int GetType();
    void Activate(CKBOOL Active = TRUE);
    CKBOOL IsActive() { return static_cast<CKBOOL>(*state_); }
    CKBehavior *GetOwner();
    void SetOwner(CKBehavior *b);
    // The links that start here, in the order they are followed.
    DLL_EXPORT int GetLinkCount();
    DLL_EXPORT CKBehaviorLink *GetLink(int pos);
    DLL_EXPORT CKERROR MoveLink(int src, int dst);

    CKBehaviorIO(CKContext *Context, CKSTRING name = NULL);
    virtual ~CKBehaviorIO();
    virtual CK_CLASSID GetClassID();

    virtual CKStateChunk *Save(CKFile *file, CKDWORD flags);
    virtual CKERROR Load(CKStateChunk *chunk, CKFile *file);

    virtual void PreDelete();
    virtual void CheckPreDeletion();

    virtual int GetMemoryOccupation();

    virtual CKERROR RemapDependencies(CKDependenciesContext &context);
    virtual CKERROR Copy(CKObject &o, CKDependenciesContext &context);

    static CKSTRING GetClassName();
    static int GetDependenciesCount(int mode);
    static CKSTRING GetDependencies(int i, int mode);
    static void Register();
    static CKBehaviorIO *CreateInstance(CKContext *Context);
    static CK_CLASSID m_ClassID;

    static CKBehaviorIO *Cast(CKObject *iO)
    {
        return CKIsChildClassOf(iO, CKCID_BEHAVIORIO) ? (CKBehaviorIO *)iO : NULL;
    }

    void SetOldFlags(CKDWORD flags);
    CKDWORD GetOldFlags();

    // In place of CKObject's functions, whose word does not hold the direction and "active" of a port.
    CKDWORD GetObjectFlags();
    void ModifyObjectFlags(CKDWORD add, CKDWORD remove);

private:
    friend struct reck2::own::Access; // reCK2's own code

    // What reCK2 keeps for its context: the table its entry and every other object is found in.
    reck2::own::Engine *engine_ = nullptr;
    // Its entry in the program module.
    reck2::program::IoId id_;
    const reck2::program::Io *node_ = nullptr;
    // Its word, in the record of its behavior or alone.
    const std::uint32_t *state_ = nullptr;
};

#endif // CKBEHAVIORIO_H
