// The public part follows include/CKBehaviorLink.h of doyaGu's CK2 (https://github.com/doyaGu/CK2, Apache License
// 2.0), at Swung0x48/CK2 50fb908; this file stays under that licence. Changed by reCK2: comments shortened, private
// part and inline bodies its own; the countdown is in the record of its graph, the rest in the program module.
#ifndef CKBEHAVIORLINK_H
#define CKBEHAVIORLINK_H

#include "CKObject.h"

#include <reck2/own/record.hpp>
#include <reck2/program/ids.hpp>

namespace reck2::program {
struct Link;
}
namespace reck2::own {
struct Access;
struct Engine;
}

class CKBehaviorLink : public CKObject
{
public:
    // Behavior IO functions
    DLL_EXPORT CKERROR SetInBehaviorIO(CKBehaviorIO *ckbioin);
    DLL_EXPORT CKERROR SetOutBehaviorIO(CKBehaviorIO *ckbioout);
    CKBehaviorIO *GetOutBehaviorIO();
    CKBehaviorIO *GetInBehaviorIO();
    int GetActivationDelay() { return state_->left; }
    void SetActivationDelay(int delay) { state_->left = static_cast<std::int16_t>(delay); }
    void ResetActivationDelay();
    // Whether its graph counts it down.
    DLL_EXPORT CKBOOL IsActivationPending();
    void SetInitialActivationDelay(int delay);
    int GetInitialActivationDelay();
    CKDWORD GetFlags();
    void SetFlags(CKDWORD flags);

    CKBehaviorLink(CKContext *Context, CKSTRING name = NULL);
    virtual ~CKBehaviorLink();
    virtual CK_CLASSID GetClassID();

    virtual CKStateChunk *Save(CKFile *file, CKDWORD flags);
    virtual CKERROR Load(CKStateChunk *chunk, CKFile *file);
    virtual void PostLoad();

    virtual void PreDelete();
    virtual void CheckPreDeletion();

    virtual int GetMemoryOccupation();
    virtual CKBOOL IsObjectUsed(CKObject *obj, CK_CLASSID cid);

    virtual CKERROR RemapDependencies(CKDependenciesContext &context);
    virtual CKERROR Copy(CKObject &o, CKDependenciesContext &context);

    static CKSTRING GetClassName();
    static int GetDependenciesCount(int mode);
    static CKSTRING GetDependencies(int i, int mode);
    static void Register();
    static CKBehaviorLink *CreateInstance(CKContext *Context);
    static CK_CLASSID m_ClassID;

    static CKBehaviorLink *Cast(CKObject *iO)
    {
        return CKIsChildClassOf(iO, CKCID_BEHAVIORLINK) ? (CKBehaviorLink *)iO : NULL;
    }

    // In place of CKObject's functions, whose word does not hold a link's flags.
    CKDWORD GetObjectFlags();
    void ModifyObjectFlags(CKDWORD add, CKDWORD remove);

private:
    friend struct reck2::own::Access; // reCK2's own code

    // What reCK2 keeps for its context: the table its entry and every other object is found in.
    reck2::own::Engine *engine_ = nullptr;
    // Its entry in the program module.
    reck2::program::LinkId id_;
    const reck2::program::Link *node_ = nullptr;
    // Its countdown, in the record of its graph or alone.
    reck2::own::Countdown *state_ = nullptr;
};

#endif // CKBEHAVIORLINK_H
