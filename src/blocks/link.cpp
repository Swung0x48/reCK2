#include "reck2/blocks/link.hpp"

// CK2's copy functions (CKCallbackFunctions.h, which it does not install).
void CK_ParameterCopier_Memcpy(CKParameter* dest, CKParameter* src);
void CK_ParameterCopier_Dword(CKParameter* dest, CKParameter* src);

namespace reck2::blocks {

namespace {

using Operand = CKBlockLink::Operand;
using Copy = CKBlockLink::Copy;

CK_PARAMETERCOPYFUNCTION copier_of(CKParameter* p) {
    const CKParameterTypeDesc* type = p->GetCKContext()->GetParameterManager()->GetParameterTypeDescription(p->GetType());
    return type ? type->CopyFunction : nullptr;
}

// Values of a type with one of these copy functions keep their size.
bool fixed_size(CKParameter* p) {
    const CK_PARAMETERCOPYFUNCTION copy = copier_of(p);
    return copy == CK_ParameterCopier_Dword || copy == CK_ParameterCopier_Memcpy;
}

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

Operand input_operand(CKParameterIn* in) {
    CKParameter* source = in ? in->GetRealSource() : nullptr;
    return source && !computed(source) && fixed_size(source) ? value_of(source) : Operand{};
}

// CKParameterOut::DataChanged, spelled out; false when a destination needs CK.
bool add_copies(CKParameterOut* out, std::vector<Copy>& copies) {
    for (int i = 0; i < out->GetDestinationCount(); ++i) {
        CKParameter* to = out->GetDestination(i);
        if (!to)
            continue;
        // CKParameterLocal::CopyValue refuses, and CKParameter::CopyValue too.
        if ((CKIsChildClassOf(to, CKCID_PARAMETERLOCAL) && static_cast<CKParameterLocal*>(to)->IsMyselfParameter()) ||
            !to->IsCompatibleWith(out))
            continue;
        const Operand value = value_of(to);
        const std::uint32_t bytes = copier_of(to) == CK_ParameterCopier_Dword ? sizeof(CKDWORD) : value.size;
        if (!fixed_size(to) || !value.data || bytes > value.size || bytes > static_cast<std::uint32_t>(out->GetDataSize()))
            return false;
        copies.push_back({value.data, bytes});
        if (CKIsChildClassOf(to, CKCID_PARAMETEROUT) && !add_copies(static_cast<CKParameterOut*>(to), copies))
            return false;
    }
    return true;
}

Operand output_operand(CKParameterOut* out, std::vector<Copy>& copies) {
    Operand o;
    if (!out || !fixed_size(out))
        return o;
    const std::size_t first = copies.size();
    if (add_copies(out, copies)) {
        o = value_of(out);
        o.first = static_cast<std::uint32_t>(first);
        o.count = static_cast<std::uint32_t>(copies.size() - first);
    } else {
        copies.resize(first);
    }
    return o;
}

Operand local_operand(CKParameterLocal* local) {
    return local && !local->IsMyselfParameter() ? value_of(local) : Operand{};
}

struct Port : CKBehaviorIO {
    static CKDWORD* word(CKBehaviorIO* io) { return static_cast<Port*>(io)->ActiveWord(); }
};

}  // namespace

std::unique_ptr<Link> link_block(CKBehavior* block) {
    auto link = std::make_unique<Link>();
    link->inputs = static_cast<std::uint32_t>(block->GetInputParameterCount());
    link->outputs = static_cast<std::uint32_t>(block->GetOutputParameterCount());
    link->locals = static_cast<std::uint32_t>(block->GetLocalParameterCount());
    link->in_ports = static_cast<std::uint32_t>(block->GetInputCount());
    link->out_ports = static_cast<std::uint32_t>(block->GetOutputCount());

    for (std::uint32_t i = 0; i < link->inputs; ++i)
        link->operands.push_back(input_operand(block->GetInputParameter(static_cast<int>(i))));
    for (std::uint32_t i = 0; i < link->outputs; ++i)
        link->operands.push_back(output_operand(block->GetOutputParameter(static_cast<int>(i)), link->all_copies));
    for (std::uint32_t i = 0; i < link->locals; ++i)
        link->operands.push_back(local_operand(block->GetLocalParameter(static_cast<int>(i))));
    for (std::uint32_t i = 0; i < link->in_ports; ++i)
        link->ports.push_back(Port::word(block->GetInput(static_cast<int>(i))));
    for (std::uint32_t i = 0; i < link->out_ports; ++i)
        link->ports.push_back(Port::word(block->GetOutput(static_cast<int>(i))));

    link->input = link->operands.data();
    link->output = link->input + link->inputs;
    link->local = link->output + link->outputs;
    link->in_port = link->ports.data();
    link->out_port = link->in_port + link->in_ports;
    link->copies = link->all_copies.data();
    if (CKParameterIn* target = block->GetTargetParameter()) {
        link->target = input_operand(target);
        link->target_class = block->GetCKContext()->GetParameterManager()->TypeToClassID(target->GetType());
    }
    return link;
}

}  // namespace reck2::blocks
