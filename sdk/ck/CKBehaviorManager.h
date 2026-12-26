// The public part follows include/CKBehaviorManager.h of doyaGu's CK2 (https://github.com/doyaGu/CK2, Apache
// License 2.0), at Swung0x48/CK2 50fb908; this file stays under that licence. Changed by reCK2: comments shortened,
// private part and inline bodies its own; behind the public part is reCK2's own frame loop.
#ifndef CKBEHAVIORMANAGER_H
#define CKBEHAVIORMANAGER_H

#include "CKDefines.h"
#include "CKBaseManager.h"
#include "CKBeObject.h"
#include "CKContext.h"
#include "XSHashTable.h"

typedef XSHashTable<int, CK_ID> BeObjectTable;
typedef BeObjectTable::Iterator BeObjectTableIt;

#define CKERR_SCRIPTSWAIT -200 // reCK2's own, of CKContext::Process: see CKBehaviorManager::ScriptsReady

namespace reck2::own {
struct Engine;
struct Access;
}

class CKBehaviorManager : public CKBaseManager
{
public:
    // Main Process
    DLL_EXPORT CKERROR Execute(float delta);
    DLL_EXPORT CKERROR ExecuteDebugStart(float delta);
    DLL_EXPORT void ManageObjectsActivity();

    // Object Management
    DLL_EXPORT int GetObjectsCount();
    DLL_EXPORT CKBeObject *GetObject(int pos);
    DLL_EXPORT CKERROR AddObject(CKBeObject *beo);
    DLL_EXPORT void SortObjects();
    DLL_EXPORT int RemoveAllObjects();

    // Setup
    DLL_EXPORT int GetBehaviorMaxIteration();
    DLL_EXPORT void SetBehaviorMaxIteration(int n);

    DLL_EXPORT int AddObjectNextFrame(CKBeObject *beo);
    DLL_EXPORT int RemoveObjectNextFrame(CKBeObject *beo);

    CKBehaviorManager(CKContext *Context);
    virtual ~CKBehaviorManager();

    virtual CKStateChunk *SaveData(CKFile *SavedFile);
    virtual CKERROR LoadData(CKStateChunk *chunk, CKFile *LoadedFile);
    virtual CKERROR OnCKPlay();
    virtual CKERROR OnCKPause();
    virtual CKERROR PreProcess();
    virtual CKERROR PreClearAll();
    virtual CKERROR PreLoad();
    virtual CKERROR PostLoad();
    virtual CKERROR SequenceDeleted(CK_ID *objids, int count);
    virtual CKERROR SequenceToBeDeleted(CK_ID *objids, int count);
    virtual CKDWORD GetValidFunctionsMask()
    {
        return CKMANAGER_FUNC_PreClearAll |
               CKMANAGER_FUNC_PreLoad |
               CKMANAGER_FUNC_PostLoad |
               CKMANAGER_FUNC_OnCKPause |
               CKMANAGER_FUNC_PreProcess |
               CKMANAGER_FUNC_OnSequenceDeleted |
               CKMANAGER_FUNC_OnSequenceToBeDeleted |
               CKMANAGER_FUNC_OnCKPlay;
    }

    XObjectPointerArray m_Behaviors;
    XObjectPointerArray m_BeObjects;
    BeObjectTable m_BeObjectNextFrame;
    CKBehavior *m_CurrentBehavior;
    int m_BehaviorMaxIteration;

    // Not in CK: the rows or columns of the array have moved, or another parameter stands in a cell. Code linked to a
    // cell is linked again. Writing a cell says nothing.
    void ArrayReshaped(CKDataArray *array);

    // Not in CK: whether the next frame can run. FALSE: a script has no compiled code, and who runs the scripts waits for
    // the host's word (reck2/blocks/shelf.hpp). CKContext::Process asks before it does anything, and gives back
    // CKERR_SCRIPTSWAIT with nothing done; it is called again when the host has chosen.
    DLL_EXPORT CKBOOL ScriptsReady();

    // Not in CK: CKBeObject::AddLastFrameMessage says that the object has a message now. Its scripts that wait for one run
    // in the next script phase.
    DLL_EXPORT void MessageCame(CKBeObject *to);

private:
    friend struct reck2::own::Access; // reCK2's own code

    // What reCK2 keeps for this context: the program module, the scripts' state and the frame's lists.
    reck2::own::Engine *engine_ = nullptr;
};

#endif // CKBEHAVIORMANAGER_H
