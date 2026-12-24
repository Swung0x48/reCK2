// The public part follows include/CKParameterOperation.h of doyaGu's CK2 (https://github.com/doyaGu/CK2, Apache
// License 2.0), at Swung0x48/CK2 50fb908; this file stays under that licence. Changed by reCK2: comments shortened,
// private part and inline bodies its own; its parameters and owner are in the program module.
#ifndef CKPARAMETEROPERATION_H
#define CKPARAMETEROPERATION_H

#include "CKObject.h"

#include <reck2/program/ids.hpp>

namespace reck2::program {
struct Operation;
}
namespace reck2::own {
struct Access;
struct Engine;
}

class CKParameterOperation : public CKObject
{
public:
    CKParameterIn *GetInParameter1();
    CKParameterIn *GetInParameter2();
    CKParameterOut *GetOutParameter();
    CKBehavior *GetOwner();
    void SetOwner(CKBehavior *beh);

    // Execution
    DLL_EXPORT CKERROR DoOperation();

    // Guid
    DLL_EXPORT CKGUID GetOperationGuid();
    DLL_EXPORT void Reconstruct(CKSTRING Name, CKGUID opguid, CKGUID ResGuid, CKGUID p1Guid, CKGUID p2Guid);
    DLL_EXPORT void Update();
    DLL_EXPORT CK_PARAMETEROPERATION GetOperationFunction();

    CKParameterOperation(CKContext *Context, CKSTRING name = NULL);
    CKParameterOperation(CKContext *Context, CKSTRING name, CKGUID OpGuid, CKGUID ResGuid, CKGUID P1Guid,
                         CKGUID P2Guid);
    virtual ~CKParameterOperation();
    virtual CK_CLASSID GetClassID();

    virtual void PreSave(CKFile *file, CKDWORD flags);
    virtual CKStateChunk *Save(CKFile *file, CKDWORD flags);
    virtual CKERROR Load(CKStateChunk *chunk, CKFile *file);
    virtual void PostLoad();

    virtual void PreDelete();

    virtual int GetMemoryOccupation();
    virtual CKBOOL IsObjectUsed(CKObject *o, CK_CLASSID cid);
    virtual CKERROR PrepareDependencies(CKDependenciesContext &context);
    virtual CKERROR RemapDependencies(CKDependenciesContext &context);
    virtual CKERROR Copy(CKObject &o, CKDependenciesContext &context);

    static CKSTRING GetClassName();
    static int GetDependenciesCount(int mode);
    static CKSTRING GetDependencies(int i, int mode);
    static void Register();
    static CKParameterOperation *CreateInstance(CKContext *Context);
    static CK_ID m_ClassID;

    static CKParameterOperation *Cast(CKObject *iO)
    {
        return CKIsChildClassOf(iO, CKCID_PARAMETEROPERATION) ? (CKParameterOperation *)iO : NULL;
    }

private:
    friend struct reck2::own::Access; // reCK2's own code

    // What reCK2 keeps for its context: the table its entry and every other object is found in.
    reck2::own::Engine *engine_ = nullptr;
    // Its entry in the program module.
    reck2::program::OperationId id_;
    const reck2::program::Operation *node_ = nullptr;
    CK_PARAMETEROPERATION function_ = nullptr; // what Update found
    bool swapped_ = false;                     // it takes the second input first
};

#endif // CKPARAMETEROPERATION_H
