// The public part follows include/CKParameterLocal.h of doyaGu's CK2 (https://github.com/doyaGu/CK2, Apache License
// 2.0), at Swung0x48/CK2 50fb908; this file stays under that license. Changed by reCK2: comments shortened, private
// part and inline bodies its own; whether it is a "myself" parameter is in the program module.
#ifndef CKPARAMETERLOCAL_H
#define CKPARAMETERLOCAL_H

#include "CKParameter.h"

class CKParameterLocal : public CKParameter
{
public:
    // Special Parameter :: This (MySelf)
    DLL_EXPORT void SetAsMyselfParameter(CKBOOL act);

    CKBOOL IsMyselfParameter();

    virtual void SetOwner(CKObject *o);
    virtual CKERROR SetValue(const void *buf, int size = 0);
    virtual CKERROR CopyValue(CKParameter *param, CKBOOL UpdateParam = TRUE);

CK_RAW_ADDRESSES:
    virtual void *GetWriteDataPtr();
public:
    virtual CKERROR SetStringValue(CKSTRING Value);

    CKParameterLocal(CKContext *Context, CKSTRING name = NULL, int type = -1);
    virtual ~CKParameterLocal();
    virtual CK_CLASSID GetClassID();

    virtual void PreDelete();

    virtual CKStateChunk *Save(CKFile *file, CKDWORD flags);
    virtual CKERROR Load(CKStateChunk *chunk, CKFile *file);

    virtual int GetMemoryOccupation();

    virtual CKERROR PrepareDependencies(CKDependenciesContext &context);
    virtual CKERROR RemapDependencies(CKDependenciesContext &context);
    virtual CKERROR Copy(CKObject &o, CKDependenciesContext &context);

    static CKSTRING GetClassName();
    static int GetDependenciesCount(int mode);
    static CKSTRING GetDependencies(int i, int mode);
    static void Register();
    static CKParameterLocal *CreateInstance(CKContext *Context);
    static CK_CLASSID m_ClassID;

    static CKParameterLocal *Cast(CKObject *iO)
    {
        return CKIsChildClassOf(iO, CKCID_PARAMETERLOCAL) ? (CKParameterLocal *)iO : NULL;
    }
};

#endif // CKPARAMETERLOCAL_H
