#include "reck2/ck/context.hpp"

#include <cstdint>
#include <memory>

// CKContext's own constructor and destructor. reCK2 keeps nothing in the
// header's fields yet: every pointer and number starts at zero, except the
// behaviour context's Context, and the managers come with the steps that
// implement them (n1-handles.md H5 on). The arguments are kept where
// CKContext::CKContext keeps them (CKContext.cpp). The behaviour context is
// filled in the body: its own constructor nulls only four of its fields, and
// value-initialising it would not zero the rest.
CKContext::CKContext(WIN_HANDLE iWin, int iRenderEngine, CKDWORD Flags)
    : m_ObjectManager(),
      m_ParameterManager(),
      m_AttributeManager(),
      m_TimeManager(),
      m_MessageManager(),
      m_BehaviorManager(),
      m_PathManager(),
      m_RenderManager(),
      m_Stats(),
      m_ProfileStats(),
      m_ProfilingEnabled(),
      m_GlobalImagesSaveOptions(),
      m_GlobalSoundsSaveOptions(),
      m_GlobalImagesSaveFormat(),
      m_FileWriteMode(),
      m_DebugContext(),
      m_MainWindow(iWin),
      m_InterfaceMode(),
      m_VirtoolsVersion(),
      m_VirtoolsBuild(),
      m_UICallBackFct(),
      m_InterfaceModeData(),
      m_Playing(),
      m_Reseted(),
      m_DeferDestroyObjects(),
      m_CurrentLevel(),
      m_InLoad(),
      m_Saving(),
      m_Init(),
      m_InitManagerOnRegister(),
      m_InClearAll(),
      m_RunTime(),
      m_UserProfileTime(),
      m_StartOptions(Flags),
      m_TempPathBuffer(),
      m_TempPathBufferAlt(),
      m_GeneralLoadMode(),
      m_3DObjectsLoadMode(),
      m_MeshLoadMode(),
      m_MatTexturesLoadMode(),
      m_UserLoadCallBack(),
      m_UserLoadCallBackArgs(),
      m_SelectedRenderEngine(static_cast<CKDWORD>(iRenderEngine)),
      m_CurrentManager(),
      m_DependenciesContext(this),
      m_DestroyObjectFlag(),
      m_GeneralRenameOption(),
      m_MatTexturesRenameOption(),
      m_CompressionLevel(),
      field_494(),
      field_498(),
      field_49C(),
      field_4A0(),
      m_PVInformation(),
      m_InDynamicCreationMode() {
    // CKContext::CKContext: Context is the context itself, the manager
    // pointers follow the managers (none yet). The reference leaves Behavior,
    // DeltaTime and the callback fields unset; here they start at zero.
    m_BehaviorContext.Behavior = nullptr;
    m_BehaviorContext.DeltaTime = 0.0f;
    m_BehaviorContext.Context = this;
    m_BehaviorContext.ParameterManager = nullptr;
    m_BehaviorContext.MessageManager = nullptr;
    m_BehaviorContext.AttributeManager = nullptr;
    m_BehaviorContext.TimeManager = nullptr;
    m_BehaviorContext.CallbackMessage = 0;
    m_BehaviorContext.CallbackArg = nullptr;
}

CKContext::~CKContext() = default;

// CKGlobals.cpp CKCreateContext / CKCloseContext, without the plugin manager
// (CK clamps the render engine to the plugins it has) and the managers' start
// (none exists yet).
CKERROR CKCreateContext(CKContext** iContext, WIN_HANDLE iWin, int iRenderEngine, CKDWORD Flags) {
    if (!iContext) return CKERR_INVALIDPARAMETER;
    *iContext = new reck2::ck::Context(iWin, iRenderEngine, Flags);
    return CK_OK;
}

CKERROR CKCloseContext(CKContext* context) {
    if (!context) return CKERR_INVALIDPARAMETER;
    delete &reck2::ck::context_of(*context);  // CKContext's destructor is not virtual
    return CK_OK;
}

namespace reck2::ck {

Context::Context(WIN_HANDLE window, int render_engine, CKDWORD flags) : CKContext(window, render_engine, flags) {}

Context::~Context() = default;

CKBehavior* Context::behavior(program::BehaviorId entry) {
    const program::Behavior* b = vm_.module.behavior(entry);
    const auto row = b ? vm_.objects.find(b->object_id) : vm_.objects.end();
    if (row == vm_.objects.end() || !(row->second.entry == program::Ref(entry)))
        return nullptr;
    if (!row->second.handle) {
        // Owned as a CKObject (its destructor is virtual), so that the row's
        // pointer is the CKObject a handle's own address gives (entry_of).
        std::shared_ptr<CKObject> handle(new CKBehavior(this, b->name ? b->name->c_str() : nullptr));
        handle->m_ID = b->object_id;
        row->second.handle = std::move(handle);
    }
    return static_cast<CKBehavior*>(static_cast<CKObject*>(row->second.handle.get()));
}

std::optional<program::Ref> Context::entry_of(const CKObject& handle) const {
    const auto row = vm_.objects.find(handle.m_ID);
    if (row == vm_.objects.end() || row->second.handle.get() != static_cast<const void*>(&handle))
        return std::nullopt;
    return row->second.entry;
}

// CKBehavior::ExecuteFunction (CKBehavior.cpp), from the point where the
// block has a function: Behavior is set and not put back, then the function
// is called with the shared context. The statistics counter and the
// profiler are not kept, and an exception or fault in the block is not
// caught (CK on MSVC turns it into CKBR_OK; n1-handles.md, what the round
// does not verify).
interp::KernelFn Context::kernel(CKBEHAVIORFCT function) {
    return [this, function](interp::BlockContext& block) -> std::int32_t {
        CKBehavior* handle = behavior(block.block());
        if (!handle || !function)
            return CKBR_GENERICERROR;
        m_BehaviorContext.Behavior = handle;
        return function(m_BehaviorContext);
    };
}

Context& context_of(CKContext& context) {
    return static_cast<Context&>(context);
}

std::optional<program::Ref> entry_of(CKObject& handle) {
    if (!handle.m_Context) return std::nullopt;
    return context_of(*handle.m_Context).entry_of(handle);
}

}  // namespace reck2::ck
