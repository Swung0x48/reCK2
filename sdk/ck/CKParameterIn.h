// The public part follows include/CKParameterIn.h of doyaGu's CK2 (https://github.com/doyaGu/CK2, Apache License
// 2.0), at Swung0x48/CK2 50fb908; this file stays under that license. Changed by reCK2: comments shortened, private
// part and inline bodies its own; its source and owner are in the program module.
#ifndef CKPARAMETERIN_H
#define CKPARAMETERIN_H

#include "CKObject.h"
#include "CKParameterOut.h"

#include <reck2/program/ids.hpp>

namespace reck2::program {
struct ParamIn;
}
namespace reck2::own {
struct Access;
struct Engine;
}

class CKParameterIn : public CKObject
{
public:
    CKERROR GetValue(void *buf);
CK_RAW_ADDRESSES:
    void *GetReadDataPtr();
public:
    CKParameterIn *GetSharedSource();
    CKParameter *GetRealSource();
    CKParameter *GetDirectSource();
    DLL_EXPORT CKERROR SetDirectSource(CKParameter *param);
    DLL_EXPORT CKERROR ShareSourceWith(CKParameterIn *param);

    // Type of the data
    DLL_EXPORT void SetType(CKParameterType type, CKBOOL UpdateSource = FALSE, CKSTRING NewName = NULL);
    DLL_EXPORT void SetGUID(CKGUID guid, CKBOOL UpdateSource = FALSE, CKSTRING NewName = NULL);
    CKParameterType GetType();
    CKGUID GetGUID();
    void SetOwner(CKObject *o);
    CKObject *GetOwner();

    CKParameterIn(CKContext *Context, CKSTRING name = NULL, int type = 0);
    virtual ~CKParameterIn();
    virtual CK_CLASSID GetClassID();

    virtual void PreSave(CKFile *file, CKDWORD flags);
    virtual CKStateChunk *Save(CKFile *file, CKDWORD flags);
    virtual CKERROR Load(CKStateChunk *chunk, CKFile *file);

    virtual void PreDelete();
    virtual void CheckPreDeletion();

    virtual int GetMemoryOccupation();
    virtual CKBOOL IsObjectUsed(CKObject *o, CK_CLASSID cid);

    virtual CKERROR PrepareDependencies(CKDependenciesContext &context);
    virtual CKERROR RemapDependencies(CKDependenciesContext &context);
    virtual CKERROR Copy(CKObject &o, CKDependenciesContext &context);

    static CKSTRING GetClassName();
    static int GetDependenciesCount(int mode);
    static CKSTRING GetDependencies(int i, int mode);
    static void Register();
    static CKParameterIn *CreateInstance(CKContext *Context);
    static CK_CLASSID m_ClassID;

    static CKParameterIn *Cast(CKObject *iO)
    {
        return CKIsChildClassOf(iO, CKCID_PARAMETERIN) ? (CKParameterIn *)iO : NULL;
    }

    void Enable(CKBOOL act = TRUE);
    CKBOOL IsEnabled();

    // In place of CKObject's functions, whose word does not hold "shared", "this" and "disabled" of an input.
    CKDWORD GetObjectFlags();
    void ModifyObjectFlags(CKDWORD add, CKDWORD remove);

protected:
    friend struct reck2::own::Access; // reCK2's own code
    friend struct CKLend;             // for blocks (reck2/blocks/lend.hpp)
    friend reck2::blocks::EngineTable reck2::blocks::engine_table();
    void *Lend(CKLoan how);

    // What reCK2 keeps for its context: the table its entry and every other object is found in.
    reck2::own::Engine *engine_ = nullptr;
    // Its entry in the program module.
    reck2::program::ParamInId id_;
    const reck2::program::ParamIn *node_ = nullptr;
    CKParameterTypeDesc *type_ = nullptr;
    const std::uint32_t *bits_ = nullptr; // "disabled"
    CKObject *owner_ = nullptr;     // an owner that is no script object; the module has the others
};

#endif // CKPARAMETERIN_H
