#pragma once

// The private parts of the classes of sdk/ck, for the files of this folder and whoever runs scripts.

#include <cstring>

#include "CKAll.h"
#include "reck2/own/engine.hpp"
#include "reck2/program/edit.hpp"
#include "reck2/program/flags.hpp"

// What a prototype declares.
struct CKBehaviorPrototype::Declared {
    XString name;
    CKGUID guid;
    CK_BEHAVIORPROTOTYPE_FLAGS flags = CK_BEHAVIORPROTOTYPE_NORMAL;
    CK_BEHAVIOR_FLAGS behavior_flags = CKBEHAVIOR_NONE;
    CK_CLASSID apply_to = 0;
    CKBEHAVIORFCT function = nullptr;
    CKBEHAVIORCALLBACKFCT callback = nullptr;
    CKDWORD callback_mask = static_cast<CKDWORD>(CKCB_BEHAVIORALL);
    void* callback_arg = nullptr;
    CKObjectDeclaration* declaration = nullptr;
    XArray<CKBEHAVIORIO_DESC*> inputs;
    XArray<CKBEHAVIORIO_DESC*> outputs;
    XArray<CKPARAMETER_DESC*> input_params;
    XArray<CKPARAMETER_DESC*> output_params;
    XArray<CKPARAMETER_DESC*> local_params;
};

// CK2's copy functions (CKCallbackFunctions.h, which it does not install). They tell the kinds of types apart.
void CK_ParameterCopier_Memcpy(CKParameter* dest, CKParameter* src);
void CK_ParameterCopier_Dword(CKParameter* dest, CKParameter* src);
void CK_ParameterCopier_SetValue(CKParameter* dest, CKParameter* src);
void CK_ParameterCopier_Nope(CKParameter* dest, CKParameter* src);

namespace reck2::own {

// After a load a port or a parameter with the name `given` shares that text; the name an author gave it stays.
inline void share_name(CKObject& o, const char* given) {
    if (given && o.GetName() && std::strcmp(o.GetName(), given) == 0)
        o.SetName(const_cast<CKSTRING>(given), TRUE);
}

// Whether a type fixes the size of its values, and they are neither an address nor own memory (own/value.hpp).
// CK_ParameterCopier_SetValue is what a type gets that is registered without a copy function, a key for one.
inline bool fixed_size(const CKParameterTypeDesc& t) {
    const CK_PARAMETERCOPYFUNCTION copy = t.CopyFunction;
    return t.DefaultSize > 0 && !(t.dwFlags & CKPARAMETERTYPE_VARIABLESIZE) && !t.CreateDefaultFunction &&
           !t.DeleteFunction &&
           (copy == CK_ParameterCopier_Dword || copy == CK_ParameterCopier_Memcpy || copy == CK_ParameterCopier_SetValue);
}

inline ValueKind value_kind(const CKParameterTypeDesc& t) {
    if (fixed_size(t))
        return ValueKind::Fixed;
    // The delete function of a structure is for its members; its bytes are their CK_IDs.
    const bool owns = t.DeleteFunction && !(t.dwFlags & CKPARAMETERTYPE_STRUCT);
    // Blocks keep addresses in buffers too.
    return owns || t.CopyFunction == CK_ParameterCopier_Nope || t.Guid == CKPGUID_VOIDBUF ? ValueKind::Address
                                                                                         : ValueKind::Sized;
}

inline program::Guid guid(CKGUID g) { return {g.d1, g.d2}; }
inline CKGUID guid(program::Guid g) { return CKGUID(g.d1, g.d2); }

struct Access {
    static Engine& engine(CKBehaviorManager& manager) { return *manager.engine_; }
    static Engine& engine(CKContext* context) { return engine(*context->GetBehaviorManager()); }

    static program::BehaviorId id(const CKBehavior* o) { return o ? o->id_ : program::BehaviorId{}; }
    static program::IoId id(const CKBehaviorIO* o) { return o ? o->id_ : program::IoId{}; }
    static program::LinkId id(const CKBehaviorLink* o) { return o ? o->id_ : program::LinkId{}; }
    static program::ParamInId id(const CKParameterIn* o) { return o ? o->id_ : program::ParamInId{}; }
    static program::ParamId id(const CKParameter* o) { return o ? o->id_ : program::ParamId{}; }
    static program::OperationId id(const CKParameterOperation* o) { return o ? o->id_ : program::OperationId{}; }
    // The entry of any object; empty for one that is no script object.
    static program::Ref entry(CKObject* o);

    // The object knows where the state of its entry lies.
    static void place(const Nodes& nodes, program::Ref entry, program::Kind kind, CKObject& o);
    static bool placed(const Nodes& nodes, program::Ref entry, CKObject& o);
    // The object knows its type again, by the entry's GUID.
    static void retype(CKParameter& p);
    static void retype(CKParameterIn& p);
    // Its value has the place its type asks for (own/value.hpp).
    static void settle(CKParameter& p);
    static const ParamValue& value(CKParameter& p) { return *p.value_; }
    static void wire(CKParameter& p) { p.engine_->scripts.nodes.wire(p.id_); }
    static bool owed(CKParameter& p) { return p.engine_->scripts.nodes.owed(p.id_); }
    // ... for whoever reads or writes the bytes: a countdown of a script that sleeps is behind (own/sleepers.hpp).
    static const ParamValue& current(CKParameter& p) {
        if (owed(p))
            wake_owner(p);
        return *p.value_;
    }
    // CKParameter::GetReadDataPtr for who only reads.
    static const std::uint8_t* read(CKParameter& p, bool update) {
        if (update && (p.node_->object_flags & program::object_flags::ParamOutParamOp))
            static_cast<CKParameterOut&>(p).Update();
        return current(p).data();
    }
    // CK's own way to a value: whoever asks can write through it.
    static void* lend(CKParameter& p) {
        if (owed(p))
            wake_owner(p);
        return p.value_->lend();
    }
    static void wake_owner(CKParameter& p) {
        const program::Ref owner = p.node_->owner;
        p.engine_->sleepers.wake({owner.index, owner.generation});
    }
    // The value of the parameter's type at the start.
    static void start_value(CKParameter& p);
    static bool forget_type(CKObject& o, const CKParameterTypeDesc* type);

    // GetFlags is the program's bits with the record's.
    static CKDWORD flags(const CKBehavior& b) { return b.node_->flags | static_cast<CKDWORD>(b.state_->flags) | b.bits_->flags(); }
    // The rest of the record's: what was asked for the next frame, whether it is skipped.
    static CKDWORD asked(const CKBehavior& b) { return static_cast<CKDWORD>(b.state_->flags); }
    static void set_flags(CKBehavior& b, CKDWORD flags);

    static void bind(CKBehavior& b, CKBEHAVIORFCT function, CKBEHAVIORCALLBACKFCT callback, CKDWORD mask, void* arg) {
        b.function_ = function;
        b.callback_ = callback;
        b.callback_mask_ = mask;
        b.callback_arg_ = arg;
    }
    static CKDWORD callback_mask(const CKBehavior& b) { return b.callback_mask_; }
    static void bind(CKParameterOperation& o, CK_PARAMETEROPERATION function, bool swapped) {
        o.function_ = function;
        o.swapped_ = swapped;
    }
    // Set by whoever runs blocks by their kernels (blocks/kernels.hpp).
    static CKBlockLink*& link(CKBehavior& b) { return b.link_; }
    static const CKBehaviorPrototype::Declared& declared(const CKBehaviorPrototype& p) { return *p.declared_; }
    static const Countdown& countdown(const CKBehaviorLink& l) { return *l.state_; }
    static void before_output(CKBehavior& b) { b.BeforeOutput(); }
};

// The object of an entry whose class the program knows.
template <typename T>
inline T* object(const Engine& e, program::Ref entry) {
    return static_cast<T*>(e.object(entry));
}

// The entry at a position of a list; empty outside it.
template <typename T>
inline T at(const std::vector<T>& list, int pos) {
    return static_cast<std::size_t>(pos) < list.size() ? list[static_cast<std::size_t>(pos)] : T{};
}

// Its object. `inline` is said here because a build with /Ob1 inlines nothing else, and blocks ask this all the time.
template <typename T, typename Id>
inline T* listed(const Engine& e, const std::vector<Id>& list, int pos) {
    return object<T>(e, at(list, pos));
}

template <typename T>
int position(const std::vector<T>& list, T x) {
    for (std::size_t i = 0; x && i < list.size(); ++i)
        if (list[i] == x)
            return static_cast<int>(i);
    return -1;
}

// The owner of a behavior in the module, which has to know the object's class. The object may be gone, its number stays.
void set_owner_object(Engine& engine, program::BehaviorId b, CK_ID owner, CKObject* object);

inline program::NameView view(const char* name) {
    return name ? program::NameView(name) : program::NameView();
}

}  // namespace reck2::own
