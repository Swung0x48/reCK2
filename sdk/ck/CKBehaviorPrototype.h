// The public part follows include/CKBehaviorPrototype.h of doyaGu's CK2 (https://github.com/doyaGu/CK2, Apache
// License 2.0), at Swung0x48/CK2 50fb908; this file stays under that licence. Changed by reCK2: comments shortened,
// private part and inline bodies its own; what is declared lies behind one pointer.
#ifndef CKBEHAVIORPROTOTYPE_H
#define CKBEHAVIORPROTOTYPE_H

#include "CKObject.h"
#include "CKObjectDeclaration.h"

namespace reck2::own
{
struct Access;
}

#define STRINGDUPLICATION

#ifdef STRINGDUPLICATION
#define MAKESTRING(a) CKStrdup(a)
#define DELETESTRING(a) CKDeletePointer(a)
#else
#define MAKESTRING(a) a
#define DELETESTRING(a)
#endif

struct CKPARAMETER_DESC
{
    char *Name; // Parameter Name
    CKGUID Guid;   // Guid identifying the type
    int Type;      // In, Out or local
    char *DefaultValueString;
    CKBYTE *DefaultValue;
    int DefaultValueSize;
    int Owner;

    DLL_EXPORT CKPARAMETER_DESC();
    DLL_EXPORT CKPARAMETER_DESC(const CKPARAMETER_DESC &d);
    DLL_EXPORT ~CKPARAMETER_DESC();
    DLL_EXPORT CKPARAMETER_DESC &operator=(const CKPARAMETER_DESC &d);
};

struct CKBEHAVIORIO_DESC
{
    char *Name; // Name of this IO
    CKDWORD Flags; // Flags In/Out/active etc

    // Ctor
    DLL_EXPORT CKBEHAVIORIO_DESC();
    // Dtor
    DLL_EXPORT ~CKBEHAVIORIO_DESC();
};

class CKBehaviorPrototype
{
public:
    // Inputs, outputs, out parameters, in parameters, local parameters and settings (special local parameters)
    virtual int DeclareInput(CKSTRING name);
    virtual int DeclareOutput(CKSTRING name);

    virtual int DeclareInParameter(CKSTRING name, CKGUID guid_type, CKSTRING defaultval = NULL);
    virtual int DeclareInParameter(CKSTRING name, CKGUID guid_type, void *defaultval, int valsize);

    virtual int DeclareOutParameter(CKSTRING name, CKGUID guid_type, CKSTRING defaultval = NULL);
    virtual int DeclareOutParameter(CKSTRING name, CKGUID guid_type, void *defaultval, int valsize);

    DLL_EXPORT int DeclareLocalParameter(CKSTRING name, CKGUID guid_type, CKSTRING defaultval = NULL);
    DLL_EXPORT int DeclareLocalParameter(CKSTRING name, CKGUID guid_type, void *defaultval, int valsize);

    DLL_EXPORT int DeclareSetting(CKSTRING name, CKGUID guid_type, CKSTRING defaultval = NULL);
    DLL_EXPORT int DeclareSetting(CKSTRING name, CKGUID guid_type, void *defaultval, int valsize);

    // Behavior Description functions
    DLL_EXPORT void SetGuid(CKGUID guid);
    DLL_EXPORT CKGUID GetGuid();

    DLL_EXPORT void SetFlags(CK_BEHAVIORPROTOTYPE_FLAGS flags);
    DLL_EXPORT CK_BEHAVIORPROTOTYPE_FLAGS GetFlags();

    DLL_EXPORT void SetApplyToClassID(CK_CLASSID cid);
    DLL_EXPORT CK_CLASSID GetApplyToClassID();

    DLL_EXPORT void SetFunction(CKBEHAVIORFCT fct);
    DLL_EXPORT CKBEHAVIORFCT GetFunction();

    DLL_EXPORT void SetBehaviorCallbackFct(CKBEHAVIORCALLBACKFCT fct, CKDWORD CallbackMask = CKCB_BEHAVIORALL,
                                           void *param = NULL);
    DLL_EXPORT CKBEHAVIORCALLBACKFCT GetBehaviorCallbackFct();

    DLL_EXPORT void SetBehaviorFlags(CK_BEHAVIOR_FLAGS flags);
    DLL_EXPORT CK_BEHAVIOR_FLAGS GetBehaviorFlags();

    DLL_EXPORT CKSTRING GetName();

    // Info Functions
    DLL_EXPORT int GetInputCount();
    DLL_EXPORT int GetOutputCount();
    DLL_EXPORT int GetInParameterCount();
    DLL_EXPORT int GetOutParameterCount();
    DLL_EXPORT int GetLocalParameterCount();
    DLL_EXPORT CKBEHAVIORIO_DESC **GetInIOList();
    DLL_EXPORT CKBEHAVIORIO_DESC **GetOutIOList();
    DLL_EXPORT CKPARAMETER_DESC **GetInParameterList();
    DLL_EXPORT CKPARAMETER_DESC **GetOutParameterList();
    DLL_EXPORT CKPARAMETER_DESC **GetLocalParameterList();

    // Typo retained for compatibility
    DLL_EXPORT CKObjectDeclaration *GetSoureObjectDeclaration();

    DLL_EXPORT int GetInIOIndex(CKSTRING name);
    DLL_EXPORT int GetOutIOIndex(CKSTRING name);
    DLL_EXPORT int GetInParamIndex(CKSTRING name);
    DLL_EXPORT int GetOutParamIndex(CKSTRING name);
    DLL_EXPORT int GetLocalParamIndex(CKSTRING name);

    DLL_EXPORT CKSTRING GetInIOName(int);
    DLL_EXPORT CKSTRING GetOutIOName(int);
    DLL_EXPORT CKSTRING GetInParamName(int);
    DLL_EXPORT CKSTRING GetOutParamName(int);
    DLL_EXPORT CKSTRING GetLocalParamName(int);

    void SetSourceObjectDeclaration(CKObjectDeclaration *decl);

    virtual ~CKBehaviorPrototype();
    CKBehaviorPrototype(CKSTRING Name);

    virtual CKBOOL IsRunTime() { return FALSE; }

private:
    friend struct reck2::own::Access; // reCK2's own code
    struct Declared;
    Declared *declared_ = nullptr;
};

#endif // CKBEHAVIORPROTOTYPE_H
