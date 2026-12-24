// CKBehaviorPrototype and the two records it describes ports and parameters with. What a prototype declares is only
// ever read back through the public functions.

#include <cstring>

#include "access.hpp"

CKPARAMETER_DESC::CKPARAMETER_DESC()
    : Name(nullptr), Type(0), DefaultValueString(nullptr), DefaultValue(nullptr), DefaultValueSize(0), Owner(-1) {}

CKPARAMETER_DESC::CKPARAMETER_DESC(const CKPARAMETER_DESC& d) : CKPARAMETER_DESC() {
    *this = d;
}

CKPARAMETER_DESC::~CKPARAMETER_DESC() {
    CKDeletePointer(Name);
    CKDeletePointer(DefaultValueString);
    delete[] DefaultValue;
}

CKPARAMETER_DESC& CKPARAMETER_DESC::operator=(const CKPARAMETER_DESC& d) {
    if (this == &d)
        return *this;
    CKDeletePointer(Name);
    CKDeletePointer(DefaultValueString);
    delete[] DefaultValue;
    Name = CKStrdup(d.Name);
    Guid = d.Guid;
    Type = d.Type;
    DefaultValueString = CKStrdup(d.DefaultValueString);
    DefaultValue = nullptr;
    DefaultValueSize = d.DefaultValueSize;
    Owner = d.Owner;
    if (d.DefaultValue && d.DefaultValueSize > 0) {
        DefaultValue = new CKBYTE[static_cast<std::size_t>(d.DefaultValueSize)];
        std::memcpy(DefaultValue, d.DefaultValue, static_cast<std::size_t>(d.DefaultValueSize));
    }
    return *this;
}

CKBEHAVIORIO_DESC::CKBEHAVIORIO_DESC() : Name(nullptr), Flags(0) {}

CKBEHAVIORIO_DESC::~CKBEHAVIORIO_DESC() {
    CKDeletePointer(Name);
}

namespace {

// CKPARAMETER_DESC::Type.
enum ParameterKind : int { Local = 0, In = 1, Out = 2, Setting = 3 };

int add(XArray<CKBEHAVIORIO_DESC*>& list, CKSTRING name, CKDWORD flags) {
    auto* const d = new CKBEHAVIORIO_DESC;
    d->Name = CKStrdup(name);
    d->Flags = flags;
    list.PushBack(d);
    return list.Size() - 1;
}

int add(XArray<CKPARAMETER_DESC*>& list, CKSTRING name, CKGUID type, ParameterKind kind, CKSTRING text) {
    auto* const d = new CKPARAMETER_DESC;
    d->Name = CKStrdup(name);
    d->Guid = type;
    d->Type = kind;
    d->DefaultValueString = CKStrdup(text);
    list.PushBack(d);
    return list.Size() - 1;
}

int add(XArray<CKPARAMETER_DESC*>& list, CKSTRING name, CKGUID type, ParameterKind kind, const void* value, int size) {
    const int pos = add(list, name, type, kind, nullptr);
    if (value && size > 0) {
        CKPARAMETER_DESC& d = *list[pos];
        d.DefaultValue = new CKBYTE[static_cast<std::size_t>(size)];
        d.DefaultValueSize = size;
        std::memcpy(d.DefaultValue, value, static_cast<std::size_t>(size));
    }
    return pos;
}

template <typename T>
void free_all(XArray<T*>& list) {
    for (int i = 0; i < list.Size(); ++i)
        delete list[i];
}

template <typename T>
int find(const XArray<T*>& list, CKSTRING name) {
    for (int i = 0; name && i < list.Size(); ++i)
        if (list[i]->Name && std::strcmp(list[i]->Name, name) == 0)
            return i;
    return -1;
}

template <typename T>
CKSTRING name_at(const XArray<T*>& list, int i) {
    return i >= 0 && i < list.Size() ? list[i]->Name : nullptr;
}

// The list as CK gives it: an array of pointers, NULL without a declaration.
template <typename T>
T** all(XArray<T*>& list) {
    return list.Size() ? list.Begin() : nullptr;
}

}  // namespace

CKBehaviorPrototype::CKBehaviorPrototype(CKSTRING Name) : declared_(new Declared) {
    declared_->name = Name ? Name : "";
}

CKBehaviorPrototype::~CKBehaviorPrototype() {
    free_all(declared_->inputs);
    free_all(declared_->outputs);
    free_all(declared_->input_params);
    free_all(declared_->output_params);
    free_all(declared_->local_params);
    delete declared_;
}

int CKBehaviorPrototype::DeclareInput(CKSTRING name) {
    return add(declared_->inputs, name, CK_BEHAVIORIO_IN);
}
int CKBehaviorPrototype::DeclareOutput(CKSTRING name) {
    return add(declared_->outputs, name, CK_BEHAVIORIO_OUT);
}
int CKBehaviorPrototype::DeclareInParameter(CKSTRING name, CKGUID guid_type, CKSTRING defaultval) {
    return add(declared_->input_params, name, guid_type, In, defaultval);
}
int CKBehaviorPrototype::DeclareInParameter(CKSTRING name, CKGUID guid_type, void* defaultval, int valsize) {
    return add(declared_->input_params, name, guid_type, In, defaultval, valsize);
}
int CKBehaviorPrototype::DeclareOutParameter(CKSTRING name, CKGUID guid_type, CKSTRING defaultval) {
    return add(declared_->output_params, name, guid_type, Out, defaultval);
}
int CKBehaviorPrototype::DeclareOutParameter(CKSTRING name, CKGUID guid_type, void* defaultval, int valsize) {
    return add(declared_->output_params, name, guid_type, Out, defaultval, valsize);
}
int CKBehaviorPrototype::DeclareLocalParameter(CKSTRING name, CKGUID guid_type, CKSTRING defaultval) {
    return add(declared_->local_params, name, guid_type, Local, defaultval);
}
int CKBehaviorPrototype::DeclareLocalParameter(CKSTRING name, CKGUID guid_type, void* defaultval, int valsize) {
    return add(declared_->local_params, name, guid_type, Local, defaultval, valsize);
}
int CKBehaviorPrototype::DeclareSetting(CKSTRING name, CKGUID guid_type, CKSTRING defaultval) {
    return add(declared_->local_params, name, guid_type, Setting, defaultval);
}
int CKBehaviorPrototype::DeclareSetting(CKSTRING name, CKGUID guid_type, void* defaultval, int valsize) {
    return add(declared_->local_params, name, guid_type, Setting, defaultval, valsize);
}

void CKBehaviorPrototype::SetGuid(CKGUID guid) { declared_->guid = guid; }
CKGUID CKBehaviorPrototype::GetGuid() { return declared_->guid; }
void CKBehaviorPrototype::SetFlags(CK_BEHAVIORPROTOTYPE_FLAGS flags) { declared_->flags = flags; }
CK_BEHAVIORPROTOTYPE_FLAGS CKBehaviorPrototype::GetFlags() { return declared_->flags; }
void CKBehaviorPrototype::SetApplyToClassID(CK_CLASSID cid) { declared_->apply_to = cid; }
CK_CLASSID CKBehaviorPrototype::GetApplyToClassID() { return declared_->apply_to; }
void CKBehaviorPrototype::SetFunction(CKBEHAVIORFCT fct) { declared_->function = fct; }
CKBEHAVIORFCT CKBehaviorPrototype::GetFunction() { return declared_->function; }
void CKBehaviorPrototype::SetBehaviorCallbackFct(CKBEHAVIORCALLBACKFCT fct, CKDWORD CallbackMask, void* param) {
    declared_->callback = fct;
    declared_->callback_mask = CallbackMask;
    declared_->callback_arg = param;
}
CKBEHAVIORCALLBACKFCT CKBehaviorPrototype::GetBehaviorCallbackFct() { return declared_->callback; }
void CKBehaviorPrototype::SetBehaviorFlags(CK_BEHAVIOR_FLAGS flags) { declared_->behavior_flags = flags; }
CK_BEHAVIOR_FLAGS CKBehaviorPrototype::GetBehaviorFlags() { return declared_->behavior_flags; }
CKSTRING CKBehaviorPrototype::GetName() { return declared_->name.Str(); }

int CKBehaviorPrototype::GetInputCount() { return declared_->inputs.Size(); }
int CKBehaviorPrototype::GetOutputCount() { return declared_->outputs.Size(); }
int CKBehaviorPrototype::GetInParameterCount() { return declared_->input_params.Size(); }
int CKBehaviorPrototype::GetOutParameterCount() { return declared_->output_params.Size(); }
int CKBehaviorPrototype::GetLocalParameterCount() { return declared_->local_params.Size(); }
CKBEHAVIORIO_DESC** CKBehaviorPrototype::GetInIOList() { return all(declared_->inputs); }
CKBEHAVIORIO_DESC** CKBehaviorPrototype::GetOutIOList() { return all(declared_->outputs); }
CKPARAMETER_DESC** CKBehaviorPrototype::GetInParameterList() { return all(declared_->input_params); }
CKPARAMETER_DESC** CKBehaviorPrototype::GetOutParameterList() { return all(declared_->output_params); }
CKPARAMETER_DESC** CKBehaviorPrototype::GetLocalParameterList() { return all(declared_->local_params); }

CKObjectDeclaration* CKBehaviorPrototype::GetSoureObjectDeclaration() { return declared_->declaration; }
void CKBehaviorPrototype::SetSourceObjectDeclaration(CKObjectDeclaration* decl) { declared_->declaration = decl; }

int CKBehaviorPrototype::GetInIOIndex(CKSTRING name) { return find(declared_->inputs, name); }
int CKBehaviorPrototype::GetOutIOIndex(CKSTRING name) { return find(declared_->outputs, name); }
int CKBehaviorPrototype::GetInParamIndex(CKSTRING name) { return find(declared_->input_params, name); }
int CKBehaviorPrototype::GetOutParamIndex(CKSTRING name) { return find(declared_->output_params, name); }
int CKBehaviorPrototype::GetLocalParamIndex(CKSTRING name) { return find(declared_->local_params, name); }
CKSTRING CKBehaviorPrototype::GetInIOName(int pos) { return name_at(declared_->inputs, pos); }
CKSTRING CKBehaviorPrototype::GetOutIOName(int pos) { return name_at(declared_->outputs, pos); }
CKSTRING CKBehaviorPrototype::GetInParamName(int pos) { return name_at(declared_->input_params, pos); }
CKSTRING CKBehaviorPrototype::GetOutParamName(int pos) { return name_at(declared_->output_params, pos); }
CKSTRING CKBehaviorPrototype::GetLocalParamName(int pos) { return name_at(declared_->local_params, pos); }
