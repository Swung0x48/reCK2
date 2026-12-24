#pragma once

// The views a building block's own source is compiled against to make its
// kernel (docs/spec/block-table.md section 2). A view is its CK class with
// inline functions, of the same names, in front of the few that blocks call
// all the time; every other function is inherited, so it is CK's own.
//
// A view adds no member and no virtual function: a pointer to any CK object,
// one a block looks up and casts included, is a pointer to its view, and goes
// back to CK as it is. A block nobody linked takes CK's own path.

#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <vector>

#if defined(_MSC_VER)
#include <excpt.h>
#endif

#include "reck2/blocks/link.hpp"
#include "reck2/lean/kernel_call.hpp"
#include "reck2/own/record.hpp"
#include "reck2/own/value.hpp"
#include "reck2/program/flags.hpp"
#include "reck2/program/program.hpp"

namespace reck2::blocks::view {

class CKParameterValue final : public ::CKParameter {
public:
    // Null when CK must compute the value first.
    static const CKParameterValue* stored(::CKParameter* p) {
        const auto* const v = static_cast<const CKParameterValue*>(p);
        return v && !(v->node_->object_flags & program::object_flags::ParamOutParamOp) ? v : nullptr;
    }
    const void* data() const { return value_->data.get(); }
    // CKParameter::GetValue into a T.
    template <class T>
    bool copy_to(T* buf) const {
        if (value_->size != static_cast<int>(sizeof(T)))
            return false;
        std::memcpy(static_cast<void*>(buf), value_->data.get(), sizeof(T));
        return true;
    }
};

class CKParameterIn final : public ::CKParameterIn {
public:
    CKERROR GetValue(void* buf) { return ::CKParameterIn::GetValue(buf); }
    template <class T>
    CKERROR GetValue(T* buf) {
        const CKParameterValue* source = CKParameterValue::stored(GetRealSource());
        return source && buf && source->copy_to(buf) ? CK_OK : ::CKParameterIn::GetValue(buf);
    }
    void* GetReadDataPtr() {
        const CKParameterValue* source = CKParameterValue::stored(GetRealSource());
        return source ? const_cast<void*>(source->data()) : ::CKParameterIn::GetReadDataPtr();
    }
};

class CKParameterOut final : public ::CKParameterOut {
public:
    void DataChanged() {
        if (!node_->destinations.empty())
            ::CKParameterOut::DataChanged();
    }
    int GetDataSize() { return value_->size; }
    void* GetWriteDataPtr() { return value_->data.get(); }
};

class CKParameterLocal final : public ::CKParameterLocal {
public:
    int GetDataSize() { return value_->size; }
    void* GetReadDataPtr(CKBOOL = TRUE) { return value_->data.get(); }
};

class CKParameterManager final : public ::CKParameterManager {
public:
    using ::CKParameterManager::IsDerivedFrom;
    CKBOOL IsDerivedFrom(CKGUID child, CKGUID parent) {
        return child == parent ? TRUE : ::CKParameterManager::IsDerivedFrom(child, parent);
    }
};

struct CKBehaviorContext;
using BlockFunction = int (*)(const CKBehaviorContext&);
// A function over the views as the engine names it: the same words behind other names. By way of the type that compilers
// take for any function.
template <class Function, class Viewed>
Function engine_function(Viewed function) {
    return reinterpret_cast<Function>(reinterpret_cast<void (*)()>(function));
}

class CKBehavior final : public ::CKBehavior {
    using Operand = CKBlockLink::Operand;

    const Operand* input(int pos) const {
        const CKBlockLink* l = link_;
        return l && static_cast<std::uint32_t>(pos) < l->inputs && l->input[pos].data ? &l->input[pos] : nullptr;
    }
    const Operand* output(int pos) const {
        const CKBlockLink* l = link_;
        return l && static_cast<std::uint32_t>(pos) < l->outputs && l->output[pos].data ? &l->output[pos] : nullptr;
    }
    const Operand* local(int pos) const {
        const CKBlockLink* l = link_;
        return l && static_cast<std::uint32_t>(pos) < l->locals && l->local[pos].data ? &l->local[pos] : nullptr;
    }
    static void activate(std::uint32_t* port, CKBOOL active) {
        *port = active ? *port | own::PortActive : *port & ~own::PortActive;
    }
    // The outputs this block has opened in the call that runs it now; null for
    // every other block. Only a running block switches its ports silently: who
    // called it reads them, and nobody expects another block's to move.
    std::uint64_t* opened() const { return link_ ? link_->opened : nullptr; }

    // The link went during the call (a string output that grew): from then on
    // the block opened its outputs in CK.
    void take_open(lean::KernelResult& to) {
        for (int i = 0; i < ::CKBehavior::GetOutputCount(); ++i)
            if (::CKBehavior::IsOutputActive(i)) {
                ::CKBehavior::ActivateOutput(i, FALSE);
                to.opened |= std::uint64_t{1} << i;
            }
    }

    CKBlockLink* begin(lean::KernelResult& to) {
        to.opened = 0;
        link_->opened = &to.opened;
        m_Context->m_BehaviorContext.Behavior = this;
        return link_;
    }
    void end(CKBlockLink* link, lean::KernelResult& to, int result) {
        to.again = false;
        if (!link->opened)
            return;  // it deleted itself, and is not there any more
        link->opened = nullptr;
        if (link_ != link)
            take_open(to);
        to.again = (result & CKBR_ACTIVATENEXTFRAME) != 0;
        if (!to.again)
            state_->flags &= ~program::behavior_flags::Active;
    }

    // A value of a T's size, in and out of a parameter's own memory.
    template <class T>
    static bool read(const Operand* o, T* buf) {
        if (!o || !buf || o->size != sizeof(T))
            return false;
        std::memcpy(static_cast<void*>(buf), o->data, sizeof(T));
        return true;
    }
    template <class T>
    static bool write(const Operand* o, const T* buf, int size) {
        if (!o || !buf || o->size != sizeof(T) || (size > 0 && size != static_cast<int>(sizeof(T))))
            return false;
        std::memcpy(o->data, static_cast<const void*>(buf), sizeof(T));
        return true;
    }
    // CKParameterOut::DataChanged.
    void send(const Operand* o) const {
        for (const CKBlockLink::Copy *c = link_->copies + o->first, *end = c + o->count; c != end; ++c)
            if (c->bytes == sizeof(CKDWORD))
                std::memcpy(c->to, o->data, sizeof(CKDWORD));
            else
                std::memcpy(c->to, o->data, c->bytes);
    }

public:
    // Ports.
    int GetInputCount() { return static_cast<int>(state_->shape.inputs); }
    int GetOutputCount() { return static_cast<int>(state_->shape.outputs); }
    CKBOOL IsInputActive(int pos) {
        const std::uint32_t* const port = Input(pos);
        return port ? static_cast<CKBOOL>(*port & own::PortActive) : FALSE;
    }
    CKBOOL IsOutputActive(int pos) {
        if (opened() && Output(pos) && (*opened() >> pos & 1))
            return static_cast<CKBOOL>(CK_BEHAVIORIO_ACTIVE);
        return ::CKBehavior::IsOutputActive(pos);
    }
    void ActivateInput(int pos, CKBOOL active = TRUE) {
        if (std::uint32_t* const port = opened() ? Input(pos) : nullptr)
            activate(port, active);
        else
            ::CKBehavior::ActivateInput(pos, active);
    }
    void ActivateOutput(int pos, CKBOOL active = TRUE) {
        std::uint64_t* const bits = opened();
        std::uint32_t* const port = bits ? Output(pos) : nullptr;
        if (!port) {
            ::CKBehavior::ActivateOutput(pos, active);
        } else if (active) {
            *bits |= std::uint64_t{1} << pos;
        } else {
            *bits &= ~(std::uint64_t{1} << pos);
            activate(port, FALSE);  // open since before the call
        }
    }

    // Input parameters.
    int GetInputParameterCount() {
        return link_ ? static_cast<int>(link_->inputs) : ::CKBehavior::GetInputParameterCount();
    }
    CKERROR GetInputParameterValue(int pos, void* buf) { return ::CKBehavior::GetInputParameterValue(pos, buf); }
    template <class T>
    CKERROR GetInputParameterValue(int pos, T* buf) {
        return read(input(pos), buf) ? CK_OK : ::CKBehavior::GetInputParameterValue(pos, buf);
    }
    void* GetInputParameterReadDataPtr(int pos) {
        const Operand* o = input(pos);
        return o ? o->data : ::CKBehavior::GetInputParameterReadDataPtr(pos);
    }
    CKObject* GetInputParameterObject(int pos) {
        CK_ID id = 0;
        return read(input(pos), &id) ? m_Context->GetObject(id) : ::CKBehavior::GetInputParameterObject(pos);
    }
    CKParameterIn* GetInputParameter(int pos) { return static_cast<CKParameterIn*>(::CKBehavior::GetInputParameter(pos)); }

    // Output parameters.
    CKERROR GetOutputParameterValue(int pos, void* buf) { return ::CKBehavior::GetOutputParameterValue(pos, buf); }
    template <class T>
    CKERROR GetOutputParameterValue(int pos, T* buf) {
        return read(output(pos), buf) ? CK_OK : ::CKBehavior::GetOutputParameterValue(pos, buf);
    }
    CKERROR SetOutputParameterValue(int pos, const void* buf, int size = 0) {
        return ::CKBehavior::SetOutputParameterValue(pos, buf, size);
    }
    template <class T>
    CKERROR SetOutputParameterValue(int pos, const T* buf, int size = 0) {
        const Operand* o = output(pos);
        if (!write(o, buf, size))
            return ::CKBehavior::SetOutputParameterValue(pos, buf, size);
        send(o);
        return CK_OK;
    }
    CKERROR SetOutputParameterObject(int pos, CKObject* object) {
        const Operand* o = output(pos);
        const CK_ID id = object ? object->GetID() : 0;
        if (!write(o, &id, 0))
            return ::CKBehavior::SetOutputParameterObject(pos, object);
        send(o);
        return CK_OK;
    }
    void* GetOutputParameterWriteDataPtr(int pos) {
        const Operand* o = output(pos);
        return o ? o->data : ::CKBehavior::GetOutputParameterWriteDataPtr(pos);
    }
    CKParameterOut* GetOutputParameter(int pos) { return static_cast<CKParameterOut*>(::CKBehavior::GetOutputParameter(pos)); }

    // Local parameters and settings.
    CKERROR GetLocalParameterValue(int pos, void* buf) { return ::CKBehavior::GetLocalParameterValue(pos, buf); }
    template <class T>
    CKERROR GetLocalParameterValue(int pos, T* buf) {
        return read(local(pos), buf) ? CK_OK : ::CKBehavior::GetLocalParameterValue(pos, buf);
    }
    CKERROR SetLocalParameterValue(int pos, const void* buf, int size = 0) {
        return ::CKBehavior::SetLocalParameterValue(pos, buf, size);
    }
    template <class T>
    CKERROR SetLocalParameterValue(int pos, const T* buf, int size = 0) {
        return write(local(pos), buf, size) ? CK_OK : ::CKBehavior::SetLocalParameterValue(pos, buf, size);
    }
    void* GetLocalParameterReadDataPtr(int pos) {
        const Operand* o = local(pos);
        return o ? o->data : ::CKBehavior::GetLocalParameterReadDataPtr(pos);
    }
    void* GetLocalParameterWriteDataPtr(int pos) {
        const Operand* o = local(pos);
        return o ? o->data : ::CKBehavior::GetLocalParameterWriteDataPtr(pos);
    }
    CKParameterLocal* GetLocalParameter(int pos) { return static_cast<CKParameterLocal*>(::CKBehavior::GetLocalParameter(pos)); }

    CKBeObject* GetTarget() {
        CK_ID id = 0;
        if (!link_ || !read(link_->target.data ? &link_->target : nullptr, &id))
            return ::CKBehavior::GetTarget();
        CKObject* object = m_Context->GetObject(id);
        return CKIsChildClassOf(object, link_->target_class) ? static_cast<CKBeObject*>(object) : nullptr;
    }

    // What the instruction does of CKBehavior::Execute (Execute and ExecuteFunction, CKBehavior.cpp), `function` in
    // the place of the block's own; what it does not, and why that may wait, is in block-table.md section 5. The
    // block is linked. As in CK2, a block that throws or crashes has done what it did until then and returned CKBR_OK,
    // where the compiler can catch both.
    int Run(BlockFunction function, lean::KernelResult& to) {
        CKBlockLink* const link = begin(to);
        const auto block = engine_function<CKBEHAVIORFCT>(function);
        int result = CKBR_OK;
#if defined(_MSC_VER)
        __try {
            result = block(m_Context->m_BehaviorContext);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            ErrorMessage(const_cast<CKSTRING>("Error"), const_cast<CKSTRING>("Execution"));
        }
#else
        result = block(m_Context->m_BehaviorContext);
#endif
        end(link, to, result);
        return result;
    }
    // The same for code compiled together with the kernel, called by its name so that the compiler sees into it. A guard
    // around each call would keep it out: the caller has one around the whole frame. Left to itself MSVC put no
    // kernel in.
    template <BlockFunction Function>
#if defined(_MSC_VER)
    [[msvc::forceinline]]
#endif
    int Call(lean::KernelResult& to) {
        CKBlockLink* const link = begin(to);
        int result;
#if defined(_MSC_VER)
        [[msvc::forceinline_calls]]
#endif
        result = Function(reinterpret_cast<const CKBehaviorContext&>(m_Context->m_BehaviorContext));
        end(link, to, result);
        return result;
    }
    // CK's own, as the views a source declares.
    CKBehavior* GetParent() { return static_cast<CKBehavior*>(::CKBehavior::GetParent()); }
    CKBehavior* GetOwnerScript() { return static_cast<CKBehavior*>(::CKBehavior::GetOwnerScript()); }
    template <class Type>
    CKParameterIn* CreateInputParameter(CKSTRING name, Type type) {
        return static_cast<CKParameterIn*>(::CKBehavior::CreateInputParameter(name, type));
    }
    template <class Type>
    CKParameterOut* CreateOutputParameter(CKSTRING name, Type type) {
        return static_cast<CKParameterOut*>(::CKBehavior::CreateOutputParameter(name, type));
    }
    template <class Type>
    CKParameterLocal* CreateLocalParameter(CKSTRING name, Type type) {
        return static_cast<CKParameterLocal*>(::CKBehavior::CreateLocalParameter(name, type));
    }
    CKParameterIn* ReplaceInputParameter(int pos, ::CKParameterIn* p) {
        return static_cast<CKParameterIn*>(::CKBehavior::ReplaceInputParameter(pos, p));
    }
    CKParameterOut* ReplaceOutputParameter(int pos, ::CKParameterOut* p) {
        return static_cast<CKParameterOut*>(::CKBehavior::ReplaceOutputParameter(pos, p));
    }
    CKParameterIn* RemoveInputParameter(int pos) { return static_cast<CKParameterIn*>(::CKBehavior::RemoveInputParameter(pos)); }
    CKParameterOut* RemoveOutputParameter(int pos) { return static_cast<CKParameterOut*>(::CKBehavior::RemoveOutputParameter(pos)); }
    CKParameterLocal* RemoveLocalParameter(int pos) { return static_cast<CKParameterLocal*>(::CKBehavior::RemoveLocalParameter(pos)); }
    // A source may choose its block's function itself.
    void SetFunction(BlockFunction function) {
        ::CKBehavior::SetFunction(engine_function<CKBEHAVIORFCT>(function));
    }
};

// `p ->* seen`: a pointer CK gave, as its view. names.inc puts it behind the
// calls through which other classes hand one to a source.
inline constexpr struct Seen {
} seen;
inline CKBehavior* operator->*(::CKBehavior* p, Seen) { return static_cast<CKBehavior*>(p); }
inline CKParameterOut* operator->*(::CKParameterOut* p, Seen) { return static_cast<CKParameterOut*>(p); }
inline CKParameterManager* operator->*(::CKParameterManager* p, Seen) { return static_cast<CKParameterManager*>(p); }

// CKBehaviorContext, naming the views. The same words in the same places, so a
// block function compiled against the views can be installed as CK's own.
struct CKBehaviorContext {
    CKBehavior* Behavior;
    float DeltaTime;
    CKContext* Context;
    CKLevel* CurrentLevel;
    CKScene* CurrentScene;
    CKScene* PreviousScene;
    CKRenderContext* CurrentRenderContext;
    CKParameterManager* ParameterManager;
    CKMessageManager* MessageManager;
    CKAttributeManager* AttributeManager;
    CKTimeManager* TimeManager;
    CKDWORD CallbackMessage;
    void* CallbackArg;

    operator const ::CKBehaviorContext&() const { return reinterpret_cast<const ::CKBehaviorContext&>(*this); }
};
static_assert(sizeof(CKBehaviorContext) == sizeof(::CKBehaviorContext));
static_assert(offsetof(CKBehaviorContext, Context) == offsetof(::CKBehaviorContext, Context));
static_assert(offsetof(CKBehaviorContext, ParameterManager) == offsetof(::CKBehaviorContext, ParameterManager));
static_assert(offsetof(CKBehaviorContext, CallbackArg) == offsetof(::CKBehaviorContext, CallbackArg));

// What a source's registration part is compiled against. It makes a prototype
// and a declaration as it always does, holding the functions compiled here,
// and gives them to nobody but its caller: CK knows only the original's.
class CKBehaviorPrototype final : public ::CKBehaviorPrototype {
public:
    void SetFunction(BlockFunction function) {
        ::CKBehaviorPrototype::SetFunction(engine_function<CKBEHAVIORFCT>(function));
    }
    using CallbackFunction = CKERROR (*)(const CKBehaviorContext&);
    void SetBehaviorCallbackFct(CallbackFunction function, CKDWORD mask = CKCB_BEHAVIORALL, void* param = nullptr) {
        ::CKBehaviorPrototype::SetBehaviorCallbackFct(engine_function<CKBEHAVIORCALLBACKFCT>(function), mask, param);
    }
};
inline CKBehaviorPrototype* new_prototype(CKSTRING name) {
    return static_cast<CKBehaviorPrototype*>(CreateCKBehaviorPrototype(name));
}

class CKObjectDeclaration final : public ::CKObjectDeclaration {
public:
    void SetCreationFunction(CKERROR (*function)(CKBehaviorPrototype**)) {
        ::CKObjectDeclaration::SetCreationFunction(engine_function<CKDLL_CREATEPROTOFUNCTION>(function));
    }
};
inline CKObjectDeclaration* new_declaration(CKSTRING name) {
    return static_cast<CKObjectDeclaration*>(CreateCKObjectDeclaration(name));
}

}  // namespace reck2::blocks::view

namespace reck2::blocks {

// One function of a block, compiled against the views. A block may have
// several and choose by its settings or types (Interpolator, Bezier
// Progression); the kernel belongs to the function that is installed, which
// CKBehavior::GetFunction gives, not to the block's guid.
struct Kernel {
    CKGUID guid;
    CKDWORD version = 0;
    // The function's name; null for the one the prototype gives.
    const char* name = nullptr;
    CKBEHAVIORFCT own = nullptr;             // the engine's
    view::BlockFunction function = nullptr;  // the same source against the views
    const char* source = nullptr;            // its file, below the building blocks' root
};

struct FunctionPair {
    const char* name;
    CKBEHAVIORFCT own;
    view::BlockFunction function;
};

// The kernels of the block a declaration made above declares. `pairs` has the
// functions the source installs, but for a function only the source can name;
// that one is the prototype's, on both sides. Frees the declaration.
void take_kernels(std::vector<Kernel>& out, CKObjectDeclaration* declaration, const char* source,
                  std::initializer_list<FunctionPair> pairs);

// The kernel of the function installed in a block; null: none is known.
const Kernel* kernel_of(const std::vector<Kernel>& kernels, CKBehavior* block);

}  // namespace reck2::blocks
