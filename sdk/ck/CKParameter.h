// The public part follows include/CKParameter.h of doyaGu's CK2 (https://github.com/doyaGu/CK2, Apache License
// 2.0), at Swung0x48/CK2 50fb908; this file stays under that license. Changed by reCK2: comments shortened, private
// part and inline bodies its own; the structure is in the program module, the value behind one pointer.
#ifndef CKPARAMETER_H
#define CKPARAMETER_H

#include "CKObject.h"

#include <reck2/blocks/lend.hpp>
#include <reck2/program/ids.hpp>

namespace reck2::program {
struct Param;
}
namespace reck2::own {
struct Access;
struct ParamValue;
struct Engine;
}

class CKParameter : public CKObject
{
public:
    // Value
    DLL_EXPORT CKObject *GetValueObject(CKBOOL update = TRUE);

    virtual CKERROR GetValue(void *buf, CKBOOL update = TRUE);
    virtual CKERROR SetValue(const void *buf, int size = 0);
    virtual CKERROR CopyValue(CKParameter *param, CKBOOL UpdateParam = TRUE);

    DLL_EXPORT CKBOOL IsCompatibleWith(CKParameter *param);

    // Data pointer
    DLL_EXPORT int GetDataSize();
CK_RAW_ADDRESSES:
    virtual void *GetReadDataPtr(CKBOOL update = TRUE);
    virtual void *GetWriteDataPtr();
public:

    // Conversion from / to string
    virtual CKERROR SetStringValue(CKSTRING Value);
    virtual int GetStringValue(char *Value, CKBOOL update = TRUE);

    // Type
    DLL_EXPORT CKParameterType GetType();
    DLL_EXPORT void SetType(CKParameterType type);
    DLL_EXPORT CKGUID GetGUID();
    DLL_EXPORT void SetGUID(CKGUID guid);
    DLL_EXPORT CK_CLASSID GetParameterClassID();

    // Owner
    virtual void SetOwner(CKObject *o);
    DLL_EXPORT CKObject *GetOwner();

    // Disabled parameters in behaviors
    DLL_EXPORT void Enable(CKBOOL act = TRUE);
    DLL_EXPORT CKBOOL IsEnabled();

    CKParameter(CKContext *Context, CKSTRING name = NULL, int type = -1);
    virtual ~CKParameter();
    virtual CK_CLASSID GetClassID();

    virtual void PreSave(CKFile *file, CKDWORD flags);
    virtual CKStateChunk *Save(CKFile *file, CKDWORD flags);
    virtual CKERROR Load(CKStateChunk *chunk, CKFile *file);

    virtual void CheckPostDeletion();

    virtual int GetMemoryOccupation();
    virtual CKBOOL IsObjectUsed(CKObject *o, CK_CLASSID cid);

    virtual CKERROR PrepareDependencies(CKDependenciesContext &context);
    virtual CKERROR RemapDependencies(CKDependenciesContext &context);
    virtual CKERROR Copy(CKObject &o, CKDependenciesContext &context);

    static CKSTRING GetClassName();
    static int GetDependenciesCount(int mode);
    static CKSTRING GetDependencies(int i, int mode);
    static void Register();
    static CKParameter *CreateInstance(CKContext *Context);
    static CK_CLASSID m_ClassID;

    static CKParameter *Cast(CKObject *iO)
    {
        return CKIsChildClassOf(iO, CKCID_PARAMETER) ? (CKParameter *)iO : NULL;
    }

    void MessageDeleteAfterUse(CKBOOL act);
    CKParameterTypeDesc *GetParameterType() { return type_; }

    // Not in CK: the type goes; every parameter of the context that has it is left without one. FALSE: there was none.
    static CKBOOL ForgetType(CKContext *context, CKParameterTypeDesc *type);

    // In place of CKObject's functions, whose word does not hold "setting", "operation", "this" and "disabled" of a
    // parameter. It does hold CK_PARAMETEROUT_DELETEAFTERUSE: CKMessage asks for that through a CKObject.
    CKDWORD GetObjectFlags();
    void ModifyObjectFlags(CKDWORD add, CKDWORD remove);

protected:                            // as in CKBehavior.h
    friend struct reck2::own::Access; // reCK2's own code
    friend class CKParameterOut;
    friend class CKParameterLocal;
    friend struct CKLend;             // for blocks (reck2/blocks/lend.hpp)
    friend reck2::blocks::EngineTable reck2::blocks::engine_table();
    void *Lend(CKLoan how, CKBOOL update = TRUE);

    // What reCK2 keeps for its context: the table its entry and every other object is found in.
    reck2::own::Engine *engine_ = nullptr;
    // Its entry in the program module.
    reck2::program::ParamId id_;
    const reck2::program::Param *node_ = nullptr;
    CKParameterTypeDesc *type_ = nullptr;
    // Its value and "disabled", wherever they lie. What may move them is decided with their home.
    const reck2::own::ParamValue *value_ = nullptr;
    CKObject *owner_ = nullptr; // an owner that is no script object; the module has the others
};

#endif // CKPARAMETER_H
