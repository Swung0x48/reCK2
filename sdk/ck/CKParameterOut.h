// The public part follows include/CKParameterOut.h of doyaGu's CK2 (https://github.com/doyaGu/CK2, Apache License
// 2.0), at Swung0x48/CK2 50fb908; this file stays under that license. Changed by reCK2: comments shortened, private
// part and inline bodies its own; its destinations are in the program module.
#ifndef CKPARAMETEROUT_H
#define CKPARAMETEROUT_H

#include "CKParameter.h"

class CKParameterOut : public CKParameter
{
public:
    // Value
    virtual CKERROR GetValue(void *buf, CKBOOL update = TRUE);
    virtual CKERROR SetValue(const void *buf, int size = 0);
    // Not in CK: SetValue, and no destination is told.
    DLL_EXPORT CKERROR SetValueOnly(const void *buf, int size = 0);
    virtual CKERROR CopyValue(CKParameter *param, CKBOOL UpdateParam = TRUE);
CK_RAW_ADDRESSES:
    virtual void *GetReadDataPtr(CKBOOL update = TRUE);
public:
    virtual int GetStringValue(char *Value, CKBOOL update = TRUE);

    // Destinations
    DLL_EXPORT void DataChanged();
    DLL_EXPORT CKERROR AddDestination(CKParameter *param, CKBOOL CheckType = TRUE);
    DLL_EXPORT void RemoveDestination(CKParameter *param);
    DLL_EXPORT int GetDestinationCount();
    DLL_EXPORT CKParameter *GetDestination(int pos);
    DLL_EXPORT void RemoveAllDestinations();

    CKParameterOut(CKContext *Context, CKSTRING name = NULL);
    virtual ~CKParameterOut();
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
    static CKParameterOut *CreateInstance(CKContext *Context);
    static CK_CLASSID m_ClassID;

    static CKParameterOut *Cast(CKObject *iO)
    {
        return CKIsChildClassOf(iO, CKCID_PARAMETEROUT) ? (CKParameterOut *)iO : NULL;
    }

    void Update();
};

#endif // CKPARAMETEROUT_H
