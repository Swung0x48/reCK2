// The classes of one site (site_view.hpp). Every answer is a constant of the
// block's shape, a value at its place, or a word of the script's block; what
// none of them gives goes to CK, and folds away where the shape has it.
//
// Included in the namespace the printer opens, after: Inputs, Outputs, Ports,
// in_at, in_size, in_type, from_float, out_at, out_size, out_type, out_class,
// send, local_at, local_size, target_at, target_size, TargetClass,
// port, manager, Operation.
//
// The members at the end of a class, after its last empty line, are those the
// registration and the callbacks of the sources use. They answer nothing a
// site could go by, and none of today's sites runs them: to be looked for in a
// block's function before its kind gets a site (native-code.md section 3).

class CKBehavior;
class CKContext;
struct CKBehaviorContext;

// The address of a value for the block's own code (reck2/blocks/lend.hpp).
RECK2_INLINE void* lend(CKLoan how, const std::byte* value, int size) {
    return how == CKLoan::Read ? const_cast<std::byte*>(value) : reck2::state::lend(value, static_cast<std::size_t>(size));
}

class CKParameter {
    ::CKParameter* real = nullptr;  // null where the shape has the value
    const std::byte* data = nullptr;
    int size = 0;

    friend struct ::CKLend;
    RECK2_INLINE void* Lend(CKLoan how, CKBOOL update = TRUE) {
        return real ? ::CKLend::Parameter(real, how, update) : lend(how, data, size);
    }

public:
    CKParameter() = default;
    RECK2_INLINE CKParameter(::CKParameter* p, const std::byte* at, int bytes) : real(p), data(at), size(bytes) {}
    // For the parameter operation a block runs (RECK2_SITE_OPERATION), which is no block's source.
    RECK2_INLINE const void* GetReadDataPtr(CKBOOL update = TRUE) { return Lend(CKLoan::Read, update); }
};
class CKParameterIn {
    ::CKBehavior* const block;
    const int i;
    const std::byte* const data;
    CKParameter source;

    ::CKParameterIn* real() const { return block->GetInputParameter(i); }

    friend struct ::CKLend;
    RECK2_INLINE void* Lend(CKLoan how) {
        return in_size(i) != 0 ? lend(how, data, in_size(i)) : ::CKLend::Parameter(real(), how);
    }

public:
    RECK2_INLINE CKParameterIn(::CKBehavior* b, const std::byte* at, int number)
        : block(b), i(number), data(at) {}
    RECK2_INLINE CKGUID GetGUID() const { return in_type(i); }
    RECK2_INLINE CKParameter* GetRealSource() {
        if (in_size(i) == NoSource)
            return nullptr;
        ::CKParameter* const own = in_size(i) != 0 ? nullptr : real()->GetRealSource();
        source = CKParameter(own, data, in_size(i));
        return in_size(i) != 0 || own ? &source : nullptr;
    }
    template <typename T>
    RECK2_INLINE CKERROR GetValue(T* to) {
        if (in_size(i) == NoSource)
            return CKERR_NOTINITIALIZED;
        if (in_size(i) != sizeof(T))
            return real()->GetValue(to);
        std::memcpy(static_cast<void*>(to), data, sizeof(T));
        return CK_OK;
    }

    void SetGUID(CKGUID, CKBOOL = TRUE) {}
    void SetName(CKSTRING) {}
};
class CKParameterOut {
    ::CKBehavior* const block;
    const std::byte* const s;
    const Refs ref;
    const int i;

    ::CKParameterOut* real() const { return block->GetOutputParameter(i); }

    friend struct ::CKLend;
    RECK2_INLINE void* Lend(CKLoan how) {
        return out_size(i) != 0 ? lend(how, out_at(s, ref, i), out_size(i)) : ::CKLend::Parameter(real(), how);
    }

public:
    RECK2_INLINE CKParameterOut(::CKBehavior* b, const std::byte* at, Refs refs, int number) : block(b), s(at), ref(refs), i(number) {}
    RECK2_INLINE CKGUID GetGUID() const { return out_type(i); }
    RECK2_INLINE CK_CLASSID GetParameterClassID() const { return out_class(i); }
    RECK2_INLINE void* GetWriteDataPtr() { return Lend(CKLoan::Write); }  // as CKParameter's
    RECK2_INLINE void DataChanged() { out_size(i) != 0 ? send(s, ref, i) : real()->DataChanged(); }
    RECK2_INLINE CKERROR SetValue(const void* from, int size = 0) {
        if (out_size(i) == 0 || (size > 0 && size != out_size(i)))
            return real()->SetValue(from, size);
        write(out_at(s, ref, i), from, static_cast<std::size_t>(out_size(i)));
        send(s, ref, i);
        return CK_OK;
    }
    // From a parameter that is no site's: one an array holds, under this class's name.
    CKERROR CopyValue(CKParameterOut* from) { return real()->CopyValue(reinterpret_cast<::CKParameterOut*>(from)); }

    void SetGUID(CKGUID) {}
};
// The operation of a block that runs one: a call of it is a call of the named function (RECK2_SITE_OPERATION).
struct CK_PARAMETEROPERATION {
    CK_PARAMETEROPERATION() = default;
    CK_PARAMETEROPERATION(::CK_PARAMETEROPERATION) {}
    explicit operator bool() const { return true; }
    void operator()(CKContext* c, CKParameterOut* to, CKParameterIn* a, CKParameterIn* b) const;
};

// A script of another object under the name CKBehavior: only to be handed on.
struct Other {};
inline constexpr Other other;
inline CKBehavior* operator->*(::CKBehavior* p, Other) {
    return reinterpret_cast<CKBehavior*>(p);
}
struct CKScene : ::CKScene {
    void Activate(CKBehavior* script, CKBOOL reset) { ::CKScene::Activate(reinterpret_cast<::CKBehavior*>(script), reset); }
    void DeActivate(CKBehavior* script) { ::CKScene::DeActivate(reinterpret_cast<::CKBehavior*>(script)); }
    using ::CKScene::Activate;
    using ::CKScene::DeActivate;
};

class CKParameterManager {
public:
    // Asked of an input's type and a float's; the shape has the answer. Of a type no input has it is no.
    RECK2_INLINE static CKBOOL IsDerivedFrom(CKGUID type, CKGUID from) {
        if (type == from)
            return TRUE;
        if (from == CKGUID(CKPGUID_FLOAT))
            return from_float(type);
        std::abort();
    }

    ::CK_PARAMETEROPERATION GetOperationFunction(CKGUID, CKGUID, CKGUID, CKGUID) { return nullptr; }
};
class CKContext {
public:
    ::CKContext* const real;
    void* const its_manager;

    RECK2_INLINE CKObject* GetObject(CK_ID id) { return real->GetObject(id); }
    RECK2_INLINE CKBaseManager* GetManagerByGuid(CKGUID) { return static_cast<CKBaseManager*>(its_manager); }
    CKScene* GetCurrentScene() { return static_cast<CKScene*>(real->GetCurrentScene()); }
    template <typename... A>
    void OutputToConsole(A... a) { real->OutputToConsole(a...); }
    template <typename... A>
    void OutputToConsoleEx(A... a) { real->OutputToConsoleEx(a...); }

    CKParameterManager* GetParameterManager() { return nullptr; }
    CKObject* CreateObject(CK_CLASSID, CKSTRING, CK_OBJECTCREATION_OPTIONS) { return nullptr; }
    CKERROR SendInterfaceMessage(CKDWORD, CKDWORD, CKDWORD) { return CKERR_INVALIDOPERATION; }
    void DestroyObject(CK_ID) {}
};

class CKBehavior {
    const std::byte* const s;
    const Refs ref;
    ::CKBehavior* const block;
    ::CKContext* const context;
    reck2::lean::native::Header& h;  // its `opened`: of this one's, what no write from outside has put into the ports yet
    // Whoever asks for a parameter gets one of these; a site asks for few.
    alignas(CKParameterIn) std::byte inputs[(Inputs ? Inputs : 1) * sizeof(CKParameterIn)];
    alignas(CKParameterOut) std::byte outputs[(Outputs ? Outputs : 1) * sizeof(CKParameterOut)];

    friend struct ::CKLend;
    RECK2_INLINE void* LendOutput(CKLoan how, int i) {
        return out_size(i) != 0 ? lend(how, out_at(s, ref, i), out_size(i)) : ::CKLend::Output(block, how, i);
    }
    // Of the operation a block runs: its number 0 names the function and whether the arguments change places. No source
    // with a site asks for another one in what it runs.
    RECK2_INLINE void* LendLocal(CKLoan how, int) {
        if (how != CKLoan::Read)
            std::abort();
        return const_cast<int*>(Operation);
    }

public:
    std::uint64_t opened = 0;

    RECK2_INLINE CKBehavior(const reck2::lean::native::Frame& f, std::uint32_t behavior)
        : s(f.s), ref(f.ref), block(f.block[behavior]), context(f.context), h(at<reck2::lean::native::Header>(f.scratch, reck2::lean::native::HeaderAt)) {}

    // Ports. An output is a bit of `opened`.
    RECK2_INLINE int GetInputCount() const { return Ports; }
    int GetOutputCount() { return block->GetOutputCount(); }
    RECK2_INLINE CKBOOL IsInputActive(int i) const { return port(s, h, i) != 0; }
    RECK2_INLINE void ActivateInput(int i, CKBOOL on = TRUE) { port(s, h, i) = on ? reck2::lean::native::PortOn : 0; }
    RECK2_INLINE void ActivateOutput(int i, CKBOOL on = TRUE) {
        const std::uint64_t bit = std::uint64_t{1} << i;
        if (on) {
            opened |= bit;
            h.opened |= bit;
        } else {
            opened &= ~bit;
            h.opened &= ~bit;
        }
    }

    // Input parameters. The printer's answers hold for a number the block has; those to another one are CK's.
    RECK2_INLINE static bool has_input(int i) { return static_cast<unsigned>(i) < static_cast<unsigned>(Inputs); }
    RECK2_INLINE int GetInputParameterCount() const { return Inputs; }
    template <typename T>
    RECK2_INLINE CKERROR GetInputParameterValue(int i, T* to) {
        if (!has_input(i))
            return CKERR_INVALIDPARAMETER;
        if (in_size(i) == NoSource)
            return CKERR_NOTINITIALIZED;
        if (in_size(i) != sizeof(T))
            return block->GetInputParameterValue(i, to);
        std::memcpy(static_cast<void*>(to), in_at(s, ref, i), sizeof(T));
        return CK_OK;
    }
    RECK2_INLINE CKObject* GetInputParameterObject(int i) {
        if (!has_input(i))
            return nullptr;
        if (in_size(i) == NoSource)
            return nullptr;
        if (in_size(i) != sizeof(CK_ID))
            return block->GetInputParameterObject(i);
        CK_ID id;
        std::memcpy(&id, in_at(s, ref, i), sizeof id);
        return context->GetObject(id);
    }
    RECK2_INLINE CKParameterIn* GetInputParameter(int i) {
        if (!has_input(i))
            return nullptr;
        return new (inputs + static_cast<std::size_t>(i) * sizeof(CKParameterIn)) CKParameterIn(block, in_at(s, ref, i), i);
    }

    // Output parameters. TT Scaleable Proximity writes to one more than it has.
    template <typename T>
    RECK2_INLINE CKERROR GetOutputParameterValue(int i, T* to) {
        if (out_size(i) != sizeof(T))
            return block->GetOutputParameterValue(i, to);
        std::memcpy(static_cast<void*>(to), out_at(s, ref, i), sizeof(T));
        return CK_OK;
    }
    template <typename T>
    RECK2_INLINE CKERROR SetOutputParameterValue(int i, const T* from, int size = 0) {
        if (static_cast<unsigned>(i) >= static_cast<unsigned>(Outputs))
            return CKERR_INVALIDPARAMETER;
        if (out_size(i) != sizeof(T) || (size > 0 && size != static_cast<int>(sizeof(T))))
            return block->SetOutputParameterValue(i, from, size);
        write(out_at(s, ref, i), from, sizeof(T));
        send(s, ref, i);
        return CK_OK;
    }
    RECK2_INLINE CKERROR SetOutputParameterObject(int i, CKObject* o) {
        const CK_ID id = o ? o->GetID() : 0;
        return SetOutputParameterValue(i, &id);
    }
    RECK2_INLINE CKParameterOut* GetOutputParameter(int i) {
        return new (outputs + static_cast<std::size_t>(i) * sizeof(CKParameterOut)) CKParameterOut(block, s, ref, i);
    }

    // Local parameters.
    RECK2_INLINE int GetLocalParameterCount() const { return Locals; }
    template <typename T>
    RECK2_INLINE CKERROR GetLocalParameterValue(int i, T* to) {
        if (local_size(i) != sizeof(T))
            return block->GetLocalParameterValue(i, to);
        if constexpr (std::is_same_v<T, reck2::blocks::BufferLocal>) {
            const auto& place = at<reck2::blocks::BufferPlace>(local_at(s, ref, i), 0);
            *to = {place.data ? reck2::state::lend(place.data, static_cast<std::size_t>(place.size)) : nullptr, place.size, place.owner};
        } else {
            std::memcpy(static_cast<void*>(to), local_at(s, ref, i), sizeof(T));
        }
        return CK_OK;
    }
    template <typename T>
    RECK2_INLINE CKERROR SetLocalParameterValue(int i, const T* from, int size = 0) {
        if (local_size(i) != sizeof(T) || (size > 0 && size != static_cast<int>(sizeof(T))))
            return block->SetLocalParameterValue(i, from, size);
        write(local_at(s, ref, i), from, sizeof(T));
        return CK_OK;
    }
    RECK2_INLINE CKObject* GetLocalParameterObject(int i) {
        CK_ID id = 0;
        GetLocalParameterValue(i, &id);
        return context->GetObject(id);
    }
    RECK2_INLINE CKERROR SetLocalParameterObject(int i, CKObject* o) {
        const CK_ID id = o ? o->GetID() : 0;
        return SetLocalParameterValue(i, &id);
    }

    CKBeObject* GetOwner() { return block->GetOwner(); }
    RECK2_INLINE CKBeObject* GetTarget() {
        if (target_size(0) != sizeof(CK_ID))
            return block->GetTarget();
        CK_ID id;
        std::memcpy(&id, target_at(s, ref, 0), sizeof id);
        CKObject* const o = context->GetObject(id);
        return CKIsChildClassOf(o, TargetClass) ? static_cast<CKBeObject*>(o) : nullptr;
    }

    // Of another object's script (Other), never of the block itself: no source with a site does that.
    void Activate(CKBOOL on, CKBOOL reset) { reinterpret_cast<::CKBehavior*>(this)->Activate(on, reset); }

    CKContext* GetCKContext() { return nullptr; }
    CKDWORD GetVersion() { return block->GetVersion(); }
    void SetFunction(int (*)(const CKBehaviorContext&)) {}
    CKParameterOut* RemoveOutputParameter(int) { return nullptr; }
    int GetOutputParameterCount() const { return Outputs; }
    template <typename... A>
    CKERROR SetInputParameterValue(A...) { return CKERR_INVALIDOPERATION; }
    CKParameterLocal* CreateLocalParameter(CKSTRING, CKGUID) { return nullptr; }
    CKParameterIn* CreateInputParameter(CKSTRING, CKGUID) { return nullptr; }
    CKParameterIn* RemoveInputParameter(int) { return nullptr; }
    ::CKBehaviorIO* GetOutput(int) { return nullptr; }
    void DeleteOutput(int) {}
    ::CKBehaviorIO* AddOutput(CKSTRING) { return nullptr; }
};

struct CKBehaviorContext {
    CKBehavior* Behavior;
    float DeltaTime;
    CKContext* Context;
    CKParameterManager* ParameterManager;
    CKDWORD CallbackMessage;
    void* CallbackArg;
};

inline void CKDestroyObject(CKParameterIn*) {}
inline void CKDestroyObject(CKParameterOut*) {}

struct CKObjectDeclaration {
    template <typename... A> void SetDescription(A...) {}
    template <typename... A> void SetCategory(A...) {}
    template <typename... A> void SetType(A...) {}
    template <typename... A> void SetGuid(A...) {}
    template <typename... A> void SetAuthorGuid(A...) {}
    template <typename... A> void SetAuthorName(A...) {}
    template <typename... A> void SetVersion(A...) {}
    template <typename... A> void SetCreationFunction(A...) {}
    template <typename... A> void SetCompatibleClassId(A...) {}
    template <typename... A> void NeedManager(A...) {}
};
struct CKBehaviorPrototype {
    template <typename... A> void DeclareInput(A...) {}
    template <typename... A> void DeclareOutput(A...) {}
    template <typename... A> void DeclareInParameter(A...) {}
    template <typename... A> void DeclareOutParameter(A...) {}
    template <typename... A> void DeclareLocalParameter(A...) {}
    template <typename... A> void DeclareSetting(A...) {}
    template <typename... A> void SetBehaviorFlags(A...) {}
    template <typename... A> void SetFlags(A...) {}
    template <typename... A> void SetFunction(A...) {}
    template <typename... A> void SetBehaviorCallbackFct(A...) {}
};
