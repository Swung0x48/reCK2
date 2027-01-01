// The public part follows include/CKBehavior.h of doyaGu's CK2 (https://github.com/doyaGu/CK2, Apache License 2.0),
// at Swung0x48/CK2 50fb908; this file stays under that license. Changed by reCK2: comments shortened, private part
// and inline bodies its own; ports, flags and countdowns are in the record of the node, the graph in the program
// module.
#ifndef CKBEHAVIOR_H
#define CKBEHAVIOR_H

#include "CKBehaviorManager.h"
#include "CKSceneObject.h"
#include "XObjectArray.h"

#include <reck2/blocks/lend.hpp>
#include <reck2/own/record.hpp>
#include <reck2/program/ids.hpp>

namespace reck2::program {
struct Behavior;
}
namespace reck2::own {
struct Access;
struct Engine;
}

struct CKBlockLink;

class CKBehavior : public CKSceneObject
{
public:
    // Behavior Typage
    DLL_EXPORT CK_BEHAVIOR_TYPE GetType();
    DLL_EXPORT void SetType(CK_BEHAVIOR_TYPE type);

    DLL_EXPORT void SetFlags(CK_BEHAVIOR_FLAGS flags);
    DLL_EXPORT CK_BEHAVIOR_FLAGS GetFlags();
    DLL_EXPORT CK_BEHAVIOR_FLAGS ModifyFlags(CKDWORD Add, CKDWORD Remove);

    // BuildingBlock or Graph
    DLL_EXPORT void UseGraph();
    DLL_EXPORT void UseFunction();
    DLL_EXPORT CKBOOL IsUsingFunction();

    // Targetable Behavior
    DLL_EXPORT CKBOOL IsTargetable();
    DLL_EXPORT CKBeObject *GetTarget();
    DLL_EXPORT CKERROR UseTarget(CKBOOL Use = TRUE);
    DLL_EXPORT CKBOOL IsUsingTarget();
    DLL_EXPORT CKParameterIn *GetTargetParameter();
    DLL_EXPORT void SetAsTargetable(CKBOOL target = TRUE);
    DLL_EXPORT CKParameterIn *ReplaceTargetParameter(CKParameterIn *targetParam);
    DLL_EXPORT CKParameterIn *RemoveTargetParameter();

    // Object type to which this behavior applies
    DLL_EXPORT CK_CLASSID GetCompatibleClassID();
    DLL_EXPORT void SetCompatibleClassID(CK_CLASSID cid);

    // Execution Function
    DLL_EXPORT void SetFunction(CKBEHAVIORFCT fct);
    DLL_EXPORT CKBEHAVIORFCT GetFunction();

    // Callbacks Function
    DLL_EXPORT void SetCallbackFunction(CKBEHAVIORCALLBACKFCT fct);
    DLL_EXPORT int CallCallbackFunction(CKDWORD Message);
    DLL_EXPORT int CallSubBehaviorsCallbackFunction(CKDWORD Message, CKGUID *behguid = NULL);

    // RunTime Functions
    DLL_EXPORT CKBOOL IsActive() { return bits_->active.on(); }
    DLL_EXPORT int Execute(float delta);

    DLL_EXPORT CKBOOL IsParentScriptActiveInScene(CKScene *scn);
    DLL_EXPORT int GetShortestDelay(CKBehavior *beh);

    // Owner Functions
    DLL_EXPORT CKBeObject *GetOwner();
    DLL_EXPORT CKBehavior *GetParent();
    // Only what GetParent answers. AddSubBehavior and RemoveSubBehavior also list the child and give it its owner.
    DLL_EXPORT void SetParent(CKBehavior *parent);
    DLL_EXPORT CKBehavior *GetOwnerScript();

    // Creation From prototype
    DLL_EXPORT CKERROR InitFromPrototype(CKBehaviorPrototype *proto);
    DLL_EXPORT CKERROR InitFromGuid(CKGUID Guid);
    DLL_EXPORT CKERROR InitFctPtrFromGuid(CKGUID Guid);
    DLL_EXPORT CKERROR InitFctPtrFromPrototype(CKBehaviorPrototype *proto);
    DLL_EXPORT CKGUID GetPrototypeGuid();
    DLL_EXPORT CKBehaviorPrototype *GetPrototype();
    DLL_EXPORT CKSTRING GetPrototypeName();
    DLL_EXPORT CKDWORD GetVersion();
    DLL_EXPORT void SetVersion(CKDWORD version);

    // Outputs
    DLL_EXPORT void ActivateOutput(int pos, CKBOOL active = TRUE)
    {
        if (static_cast<std::uint32_t>(pos) >= direct_outputs_)
            return ActivateWide(pos, active, false);
        BeforeOutput();
        reck2::state::write(state_->outputs() + pos, active ? reck2::own::PortActive : 0);
    }
    DLL_EXPORT CKBOOL IsOutputActive(int pos)
    {
        const std::uint32_t *port = Output(pos);
        return port ? static_cast<CKBOOL>(*port) : FALSE;
    }
    DLL_EXPORT CKBehaviorIO *RemoveOutput(int pos);
    DLL_EXPORT CKERROR DeleteOutput(int pos);
    DLL_EXPORT CKBehaviorIO *GetOutput(int pos);
    DLL_EXPORT int GetOutputCount() { return static_cast<int>(state_->shape.outputs); }
    DLL_EXPORT int GetOutputPosition(CKBehaviorIO *io);
    DLL_EXPORT int AddOutput(CKSTRING name);
    DLL_EXPORT CKBehaviorIO *ReplaceOutput(int pos, CKBehaviorIO *io);
    DLL_EXPORT CKBehaviorIO *CreateOutput(CKSTRING name);

    // Inputs
    DLL_EXPORT void ActivateInput(int pos, CKBOOL active = TRUE)
    {
        if (static_cast<std::uint32_t>(pos) >= direct_inputs_)
            return ActivateWide(pos, active, true);
        if (m_Context->m_BehaviorManager->m_CurrentBehavior != this)
            WakeScript();
        reck2::state::write(state_->inputs() + pos, active ? reck2::own::PortActive : 0);
    }
    DLL_EXPORT CKBOOL IsInputActive(int pos)
    {
        const std::uint32_t *port = Input(pos);
        return port ? static_cast<CKBOOL>(*port) : FALSE;
    }
    DLL_EXPORT CKBehaviorIO *RemoveInput(int pos);
    DLL_EXPORT CKERROR DeleteInput(int pos);
    DLL_EXPORT CKBehaviorIO *GetInput(int pos);
    DLL_EXPORT int GetInputCount() { return static_cast<int>(state_->shape.inputs); }
    DLL_EXPORT int GetInputPosition(CKBehaviorIO *io);
    DLL_EXPORT int AddInput(CKSTRING name);
    DLL_EXPORT CKBehaviorIO *ReplaceInput(int pos, CKBehaviorIO *io);
    DLL_EXPORT CKBehaviorIO *CreateInput(CKSTRING name);

    // inputs Parameters
    DLL_EXPORT CKERROR ExportInputParameter(CKParameterIn *p);
    DLL_EXPORT CKParameterIn *CreateInputParameter(CKSTRING name, CKParameterType type);
    DLL_EXPORT CKParameterIn *CreateInputParameter(CKSTRING name, CKGUID guid);
    DLL_EXPORT CKParameterIn *InsertInputParameter(int pos, CKSTRING name, CKParameterType type);
    DLL_EXPORT void AddInputParameter(CKParameterIn *in);
    DLL_EXPORT int GetInputParameterPosition(CKParameterIn *in);
    DLL_EXPORT CKParameterIn *GetInputParameter(int pos);
    DLL_EXPORT CKParameterIn *RemoveInputParameter(int pos);
    DLL_EXPORT CKParameterIn *ReplaceInputParameter(int pos, CKParameterIn *param);
    DLL_EXPORT int GetInputParameterCount();
    DLL_EXPORT CKERROR GetInputParameterValue(int pos, void *buf);
CK_RAW_ADDRESSES:
    DLL_EXPORT void *GetInputParameterReadDataPtr(int pos);
public:
    DLL_EXPORT CKObject *GetInputParameterObject(int pos);
    DLL_EXPORT CKBOOL IsInputParameterEnabled(int pos);
    DLL_EXPORT void EnableInputParameter(int pos, CKBOOL enable);

    // outputs Parameters
    DLL_EXPORT CKERROR ExportOutputParameter(CKParameterOut *p);
    DLL_EXPORT CKParameterOut *CreateOutputParameter(CKSTRING name, CKParameterType type);
    DLL_EXPORT CKParameterOut *CreateOutputParameter(CKSTRING name, CKGUID guid);
    DLL_EXPORT CKParameterOut *InsertOutputParameter(int pos, CKSTRING name, CKParameterType type);
    DLL_EXPORT CKParameterOut *GetOutputParameter(int pos);
    DLL_EXPORT int GetOutputParameterPosition(CKParameterOut *p);
    DLL_EXPORT CKParameterOut *ReplaceOutputParameter(int pos, CKParameterOut *p);
    DLL_EXPORT CKParameterOut *RemoveOutputParameter(int pos);
    DLL_EXPORT void AddOutputParameter(CKParameterOut *out);
    DLL_EXPORT int GetOutputParameterCount();
    DLL_EXPORT CKERROR GetOutputParameterValue(int pos, void *buf);
    DLL_EXPORT CKERROR SetOutputParameterValue(int pos, const void *buf, int size = 0);
CK_RAW_ADDRESSES:
    DLL_EXPORT void *GetOutputParameterWriteDataPtr(int pos);
public:
    DLL_EXPORT CKERROR SetOutputParameterObject(int pos, CKObject *obj);
    DLL_EXPORT CKObject *GetOutputParameterObject(int pos);
    DLL_EXPORT CKBOOL IsOutputParameterEnabled(int pos);
    DLL_EXPORT void EnableOutputParameter(int pos, CKBOOL enable);

    DLL_EXPORT void SetInputParameterDefaultValue(CKParameterIn *pin, CKParameter *plink);

    // Local Parameters
    DLL_EXPORT CKParameterLocal *CreateLocalParameter(CKSTRING name, CKParameterType type);
    DLL_EXPORT CKParameterLocal *CreateLocalParameter(CKSTRING name, CKGUID guid);
    DLL_EXPORT CKParameterLocal *GetLocalParameter(int pos);
    DLL_EXPORT CKParameterLocal *RemoveLocalParameter(int pos);
    DLL_EXPORT void AddLocalParameter(CKParameterLocal *loc);
    DLL_EXPORT int GetLocalParameterPosition(CKParameterLocal *);
    DLL_EXPORT int GetLocalParameterCount();
    DLL_EXPORT CKERROR GetLocalParameterValue(int pos, void *buf);
    DLL_EXPORT CKERROR SetLocalParameterValue(int pos, const void *buf, int size = 0);
CK_RAW_ADDRESSES:
    DLL_EXPORT void *GetLocalParameterWriteDataPtr(int pos);
    DLL_EXPORT void *GetLocalParameterReadDataPtr(int pos);
public:
    DLL_EXPORT CKObject *GetLocalParameterObject(int pos);
    DLL_EXPORT CKERROR SetLocalParameterObject(int pos, CKObject *obj);
    DLL_EXPORT CKBOOL IsLocalParameterSetting(int pos);

    // Run Time Graph : Activation
    DLL_EXPORT void Activate(CKBOOL Active = TRUE, CKBOOL breset = FALSE);

    // Run Time Graph : Sub Behaviors
    DLL_EXPORT CKERROR AddSubBehavior(CKBehavior *cbk);
    DLL_EXPORT CKBehavior *RemoveSubBehavior(CKBehavior *cbk);
    DLL_EXPORT CKBehavior *RemoveSubBehavior(int pos);
    DLL_EXPORT CKBehavior *GetSubBehavior(int pos);
    DLL_EXPORT int GetSubBehaviorCount();
    // Moves a child to dst, those between shift. Refused if one of them, dst included, has another priority.
    DLL_EXPORT CKERROR MoveSubBehavior(int src, int dst);
    // Not in CK: puts the sub-behaviors in this order, whatever their priorities. FALSE, and nothing changes, unless
    // `order` is what the graph has now, each once.
    DLL_EXPORT CKBOOL SetSubBehaviorOrder(CKBehavior *const *order, int count);

    // Run Time Graph : Links between sub behaviors
    DLL_EXPORT CKERROR AddSubBehaviorLink(CKBehaviorLink *cbkl);
    DLL_EXPORT CKBehaviorLink *RemoveSubBehaviorLink(CKBehaviorLink *cbkl);
    DLL_EXPORT CKBehaviorLink *RemoveSubBehaviorLink(int pos);
    DLL_EXPORT CKBehaviorLink *GetSubBehaviorLink(int pos);
    DLL_EXPORT int GetSubBehaviorLinkCount();

    // Run Time Graph : Parameter Operation
    DLL_EXPORT CKERROR AddParameterOperation(CKParameterOperation *op);
    DLL_EXPORT CKParameterOperation *GetParameterOperation(int pos);
    DLL_EXPORT CKParameterOperation *RemoveParameterOperation(int pos);
    DLL_EXPORT CKParameterOperation *RemoveParameterOperation(CKParameterOperation *op);
    DLL_EXPORT int GetParameterOperationCount();

    // Run Time Graph : Behavior Priority
    DLL_EXPORT int GetPriority();
    DLL_EXPORT void SetPriority(int priority);

    // Profiling
    DLL_EXPORT float GetLastExecutionTime();

    DLL_EXPORT CKERROR SetOwner(CKBeObject *owner, CKBOOL callback = TRUE);
    DLL_EXPORT CKERROR SetSubBehaviorOwner(CKBeObject *owner, CKBOOL callback = TRUE);

    DLL_EXPORT void NotifyEdition();
    DLL_EXPORT void NotifySettingsEdition();

    DLL_EXPORT CKStateChunk *GetInterfaceChunk();
    DLL_EXPORT void SetInterfaceChunk(CKStateChunk *state);

    CKBehavior(CKContext *Context, CKSTRING name = NULL);
    virtual ~CKBehavior();
    virtual CK_CLASSID GetClassID();

    virtual void PreSave(CKFile *file, CKDWORD flags);
    virtual CKStateChunk *Save(CKFile *file, CKDWORD flags);
    virtual CKERROR Load(CKStateChunk *chunk, CKFile *file);
    virtual void PostLoad();

    virtual void PreDelete();

    virtual int GetMemoryOccupation();
    virtual CKBOOL IsObjectUsed(CKObject *obj, CK_CLASSID cid);

    virtual CKERROR PrepareDependencies(CKDependenciesContext &context);
    virtual CKERROR RemapDependencies(CKDependenciesContext &context);
    virtual CKERROR Copy(CKObject &o, CKDependenciesContext &context);

    static CKSTRING GetClassName();
    static int GetDependenciesCount(int mode);
    static CKSTRING GetDependencies(int i, int mode);
    static void Register();
    static CKBehavior *CreateInstance(CKContext *Context);
    static CK_CLASSID m_ClassID;

    static CKBehavior *Cast(CKObject *iO)
    {
        return CKIsChildClassOf(iO, CKCID_BEHAVIOR) ? (CKBehavior *)iO : NULL;
    }

    void Reset();
    void ErrorMessage(CKSTRING Error, CKSTRING Context, CKBOOL ShowOwner = TRUE, CKBOOL ShowScript = TRUE);
    void ErrorMessage(CKSTRING Error, CKDWORD Context, CKBOOL ShowOwner = TRUE, CKBOOL ShowScript = TRUE);
    void SetPrototypeGuid(CKGUID ckguid);

    // Protected in CK2, whose CKBeObject and CKFile are friends there and call them.
    static int BehaviorPrioritySort(CKObject *o1, CKObject *o2);
    static int BehaviorPrioritySort(const void *elem1, const void *elem2);
    void ResetExecutionTime();
    void ApplyPatchLoad();

protected:                            // for the views the blocks' kernels are compiled against (reck2/blocks/view.hpp)
    friend struct reck2::own::Access; // reCK2's own code
    friend struct CKLend;             // for blocks (reck2/blocks/lend.hpp)
    friend reck2::blocks::EngineTable reck2::blocks::engine_table();
    void *LendInput(CKLoan how, int pos);
    void *LendOutput(CKLoan how, int pos);
    void *LendLocal(CKLoan how, int pos);

    // What reCK2 keeps for its context: the table its entry and every other object is found in.
    reck2::own::Engine *engine_ = nullptr;
    // Its entry in the program module.
    reck2::program::BehaviorId id_;
    const reck2::program::Behavior *node_ = nullptr;
    // Its record, alone or in its script's block; there from the constructor on.
    const reck2::own::NodeRecord *state_ = nullptr;
    const reck2::own::RunBits *bits_ = nullptr; // whether it is on, whether it waits for a message
    // Of a block: where its values are, while that holds (reck2/own/block_link.hpp). The value members ask it first.
    CKBlockLink *link_ = nullptr;

    // Of a block: what it runs and whom it tells, as CK's program calls them. The module has their names.
    CKBEHAVIORFCT function_ = nullptr;
    CKBEHAVIORCALLBACKFCT callback_ = nullptr;
    CKDWORD callback_mask_ = 0;
    void *callback_arg_ = nullptr;

    float execution_time_ = 0.0f;
    // A wide list has no direct writes. The ordinary bounds check selects its indexed writer.
    std::uint16_t direct_inputs_ = 0;
    std::uint16_t direct_outputs_ = 0;
    CKStateChunk *interface_chunk_ = nullptr;

    // Before one of its outputs is switched, by this class or by the port. A block's own outputs are looked at after its
    // call; one that is switched at any other time, whoever runs the scripts has to hear of (reck2/own/runner.hpp).
    void BeforeOutput()
    {
        if (m_Context->m_BehaviorManager->m_CurrentBehavior != this)
            TellRunner();
    }
    DLL_EXPORT void ActivateWide(int pos, CKBOOL active, bool input);
    DLL_EXPORT void TellRunner();
    // Somebody else than the block switches an input: its script may sleep (reck2/own/sleepers.hpp).
    DLL_EXPORT void WakeScript();

    const std::uint32_t *Input(int pos) const
    {
        return static_cast<std::uint32_t>(pos) < state_->shape.inputs ? state_->inputs() + pos : nullptr;
    }
    const std::uint32_t *Output(int pos) const
    {
        return static_cast<std::uint32_t>(pos) < state_->shape.outputs ? state_->outputs() + pos : nullptr;
    }
};

#endif // CKBEHAVIOR_H
