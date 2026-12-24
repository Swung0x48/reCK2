#include "reck2/blocks/link.hpp"

#include <algorithm>

// CK2's copy functions (CKCallbackFunctions.h, which it does not install).
void CK_ParameterCopier_Memcpy(CKParameter* dest, CKParameter* src);
void CK_ParameterCopier_Dword(CKParameter* dest, CKParameter* src);
void CK_ParameterCopier_SetValue(CKParameter* dest, CKParameter* src);
void CK_ParameterCopier_Nope(CKParameter* dest, CKParameter* src);

namespace reck2::blocks {

namespace {

using Operand = CKBlockLink::Operand;
using Copy = CKBlockLink::Copy;

const CKParameterTypeDesc* type_of(CKParameter* p) {
    return p->GetCKContext()->GetParameterManager()->GetParameterTypeDescription(p->GetType());
}
CK_PARAMETERCOPYFUNCTION copier_of(CKParameter* p) {
    const CKParameterTypeDesc* const type = type_of(p);
    return type ? type->CopyFunction : nullptr;
}
bool has_size_of_type(CKParameter* p) {
    const CKParameterTypeDesc* const type = type_of(p);
    return type && !(type->dwFlags & CKPARAMETERTYPE_VARIABLESIZE) && type->DefaultSize > 0 && p->GetDataSize() == type->DefaultSize;
}

}  // namespace

// SetValue is what a type gets that is registered without a copy function (a key): it gives the destination the source's
// size, so between values of the type's own size it is a plain copy. Nope is a pointer's: nothing is copied into one.
bool fixed_size(CKParameter* p) {
    const CK_PARAMETERCOPYFUNCTION copy = copier_of(p);
    return copy == CK_ParameterCopier_Dword || copy == CK_ParameterCopier_Memcpy ||
           ((copy == CK_ParameterCopier_SetValue || copy == CK_ParameterCopier_Nope) && has_size_of_type(p));
}

namespace {

bool computed(CKParameter* p) {
    return (p->GetObjectFlags() & CK_PARAMETEROUT_PARAMOP) != 0;
}

Operand value_of(CKParameter* p) {
    Operand o;
    o.data = p->GetReadDataPtr(FALSE);
    o.size = o.data ? static_cast<std::uint32_t>(p->GetDataSize()) : 0;
    if (o.size == 0)
        o.data = nullptr;
    return o;
}

using Objects = std::vector<CKObject*>;

// False when it is there already.
bool note(CKObject* object, Objects& objects) {
    if (std::find(objects.begin(), objects.end(), object) != objects.end())
        return false;
    objects.push_back(object);
    return true;
}

Operand input_operand(CKParameterIn* in, Objects& objects) {
    for (CKParameterIn* shared = in; shared && note(shared, objects); shared = shared->GetSharedSource()) {
    }
    CKParameter* source = in ? in->GetRealSource() : nullptr;
    if (source)
        note(source, objects);
    return source && !computed(source) && fixed_size(source) ? value_of(source) : Operand{};
}

// CKParameterOut::DataChanged, spelled out; false when a destination needs CK.
bool add_copies(CKParameterOut* out, std::vector<Copy>& copies, Objects& objects) {
    bool all = true;
    for (int i = 0; i < out->GetDestinationCount(); ++i) {
        CKParameter* to = out->GetDestination(i);
        if (!to)
            continue;
        note(to, objects);
        // CKParameterLocal::CopyValue refuses, and CKParameter::CopyValue too.
        if ((CKIsChildClassOf(to, CKCID_PARAMETERLOCAL) && static_cast<CKParameterLocal*>(to)->IsMyselfParameter()) ||
            !to->IsCompatibleWith(out))
            continue;
        const CK_PARAMETERCOPYFUNCTION copy = copier_of(to);
        if (copy != CK_ParameterCopier_Nope) {
            const Operand value = value_of(to);
            const std::uint32_t bytes = copy == CK_ParameterCopier_Dword ? sizeof(CKDWORD) : value.size;
            const std::uint32_t given = static_cast<std::uint32_t>(out->GetDataSize());
            all = all && fixed_size(to) && value.data && bytes <= value.size && bytes <= given &&
                  (bytes == given || copy != CK_ParameterCopier_SetValue);
            copies.push_back({value.data, bytes});
        }
        if (CKIsChildClassOf(to, CKCID_PARAMETEROUT) && !add_copies(static_cast<CKParameterOut*>(to), copies, objects))
            all = false;
    }
    return all;
}

Operand output_operand(CKParameterOut* out, std::vector<Copy>& copies, Objects& objects) {
    Operand o;
    if (!out)
        return o;
    note(out, objects);
    const std::size_t first = copies.size();
    if (add_copies(out, copies, objects) && fixed_size(out)) {
        o = value_of(out);
        o.first = static_cast<std::uint32_t>(first);
        o.count = static_cast<std::uint32_t>(copies.size() - first);
    } else {
        copies.resize(first);
    }
    return o;
}

Operand local_operand(CKParameterLocal* local, Objects& objects) {
    if (local)
        note(local, objects);
    return local && !local->IsMyselfParameter() ? value_of(local) : Operand{};
}

struct Port : CKBehaviorIO {
    static CKDWORD* word(CKBehaviorIO* io, Objects& objects) {
        note(io, objects);
        return static_cast<Port*>(io)->ActiveWord();
    }
};

}  // namespace

bool has_its_sources(const lean::BlockRow& row, CKBehavior* block) {
    for (int i = 0; row.is(lean::block::NeedsSources) && i < block->GetInputParameterCount(); ++i)
        if (!block->GetInputParameter(i)->GetRealSource())
            return false;
    return true;
}

std::unique_ptr<Link> link_block(CKBehavior* block) {
    auto link = std::make_unique<Link>();
    note(block, link->objects);
    link->inputs = static_cast<std::uint32_t>(block->GetInputParameterCount());
    link->outputs = static_cast<std::uint32_t>(block->GetOutputParameterCount());
    link->locals = static_cast<std::uint32_t>(block->GetLocalParameterCount());
    link->in_ports = static_cast<std::uint32_t>(block->GetInputCount());
    link->out_ports = static_cast<std::uint32_t>(block->GetOutputCount());

    for (std::uint32_t i = 0; i < link->inputs; ++i)
        link->operands.push_back(input_operand(block->GetInputParameter(static_cast<int>(i)), link->objects));
    for (std::uint32_t i = 0; i < link->outputs; ++i)
        link->operands.push_back(output_operand(block->GetOutputParameter(static_cast<int>(i)), link->all_copies, link->objects));
    for (std::uint32_t i = 0; i < link->locals; ++i)
        link->operands.push_back(local_operand(block->GetLocalParameter(static_cast<int>(i)), link->objects));
    for (std::uint32_t i = 0; i < link->in_ports; ++i)
        link->ports.push_back(Port::word(block->GetInput(static_cast<int>(i)), link->objects));
    for (std::uint32_t i = 0; i < link->out_ports; ++i)
        link->ports.push_back(Port::word(block->GetOutput(static_cast<int>(i)), link->objects));

    link->input = link->operands.data();
    link->output = link->input + link->inputs;
    link->local = link->output + link->outputs;
    link->in_port = link->ports.data();
    link->out_port = link->in_port + link->in_ports;
    link->copies = link->all_copies.data();
    if (CKParameterIn* target = block->GetTargetParameter()) {
        link->target = input_operand(target, link->objects);
        link->target_class = block->GetCKContext()->GetParameterManager()->TypeToClassID(target->GetType());
    }
    return link;
}

}  // namespace reck2::blocks
