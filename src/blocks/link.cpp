#include "reck2/blocks/link.hpp"

#include <algorithm>

#include "../classes/access.hpp"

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
// Whether a value of its type can be of a fixed size.
bool can_be_fixed(CKParameter* p) {
    const CKParameterTypeDesc* const type = type_of(p);
    const CK_PARAMETERCOPYFUNCTION copy = type ? type->CopyFunction : nullptr;
    return copy == CK_ParameterCopier_Dword || copy == CK_ParameterCopier_Memcpy ||
           ((copy == CK_ParameterCopier_SetValue || copy == CK_ParameterCopier_Nope) &&
            !(type->dwFlags & CKPARAMETERTYPE_VARIABLESIZE) && type->DefaultSize > 0);
}

}  // namespace

// SetValue is what a type gets that is registered without a copy function (a key): it gives the destination the source's
// size, so between values of the type's own size it is a plain copy. Nope is a pointer's: nothing is copied into one.
bool fixed_size(CKParameter* p) {
    const CK_PARAMETERCOPYFUNCTION copy = copier_of(p);
    return can_be_fixed(p) && (copy == CK_ParameterCopier_Dword || copy == CK_ParameterCopier_Memcpy ||
                               p->GetDataSize() == type_of(p)->DefaultSize);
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

// False when it is there already.
bool note(CKObject* object, Link& link) {
    const program::Ref entry = own::Access::entry(object);
    if (std::find(link.entries.begin(), link.entries.end(), entry) != link.entries.end())
        return false;
    link.entries.push_back(entry);
    return true;
}
void note_value(CKParameter* p, Link& link) {
    if (note(p, link) && can_be_fixed(p))
        link.values.push_back(link.entries.back());
}

// The address goes into code: whoever wrote the value would not know that somebody else reads or counts it.
Operand wire_to(CKParameter* p) {
    const Operand o = value_of(p);
    own::Access::value(*p).wired = true;
    return o;
}

Operand input_operand(CKParameterIn* in, Link& link) {
    for (CKParameterIn* shared = in; shared && note(shared, link); shared = shared->GetSharedSource()) {
    }
    CKParameter* source = in ? in->GetRealSource() : nullptr;
    if (source)
        note_value(source, link);
    return source && !computed(source) && fixed_size(source) ? wire_to(source) : Operand{};
}

// CKParameterOut::DataChanged, spelled out; false when a destination needs CK.
bool add_copies(CKParameterOut* out, Link& link) {
    bool all = true;
    for (int i = 0; i < out->GetDestinationCount(); ++i) {
        CKParameter* to = out->GetDestination(i);
        if (!to)
            continue;
        note_value(to, link);
        // CKParameterLocal::CopyValue refuses, and CKParameter::CopyValue too.
        if ((CKIsChildClassOf(to, CKCID_PARAMETERLOCAL) && static_cast<CKParameterLocal*>(to)->IsMyselfParameter()) ||
            !to->IsCompatibleWith(out))
            continue;
        const CK_PARAMETERCOPYFUNCTION copy = copier_of(to);
        if (copy != CK_ParameterCopier_Nope) {
            const Operand value = wire_to(to);
            const std::uint32_t bytes = copy == CK_ParameterCopier_Dword ? sizeof(CKDWORD) : value.size;
            const std::uint32_t given = static_cast<std::uint32_t>(out->GetDataSize());
            all = all && fixed_size(to) && value.data && bytes <= value.size && bytes <= given &&
                  (bytes == given || copy != CK_ParameterCopier_SetValue);
            link.all_copies.push_back({value.data, bytes});
        }
        if (CKIsChildClassOf(to, CKCID_PARAMETEROUT) && !add_copies(static_cast<CKParameterOut*>(to), link))
            all = false;
    }
    return all;
}

Operand output_operand(CKParameterOut* out, Link& link) {
    Operand o;
    if (!out)
        return o;
    note_value(out, link);
    std::vector<Copy>& copies = link.all_copies;
    const std::size_t first = copies.size();
    if (add_copies(out, link) && fixed_size(out)) {
        o = value_of(out);
        o.first = static_cast<std::uint32_t>(first);
        o.count = static_cast<std::uint32_t>(copies.size() - first);
    } else {
        copies.resize(first);
    }
    return o;
}

Operand local_operand(CKParameterLocal* local, Link& link) {
    if (local)
        note_value(local, link);
    return local && !local->IsMyselfParameter() && fixed_size(local) ? value_of(local) : Operand{};
}

}  // namespace

bool has_its_sources(const lean::BlockRow& row, CKBehavior* block) {
    for (int i = 0; row.is(lean::block::NeedsSources) && i < block->GetInputParameterCount(); ++i)
        if (!block->GetInputParameter(i)->GetRealSource())
            return false;
    return true;
}

void link_block(CKBehavior* block, Link& link) {
    link.operands.clear();
    link.all_copies.clear();
    link.entries.clear();
    link.values.clear();
    note(block, link);
    link.inputs = static_cast<std::uint32_t>(block->GetInputParameterCount());
    link.outputs = static_cast<std::uint32_t>(block->GetOutputParameterCount());
    link.locals = static_cast<std::uint32_t>(block->GetLocalParameterCount());

    const auto add = [&link](auto* parameter, auto operand) {
        link.operands.push_back(operand(parameter, link));
        link.operands.back().object = parameter;
    };
    for (std::uint32_t i = 0; i < link.inputs; ++i)
        add(block->GetInputParameter(static_cast<int>(i)), input_operand);
    for (std::uint32_t i = 0; i < link.outputs; ++i)
        add(block->GetOutputParameter(static_cast<int>(i)), output_operand);
    for (std::uint32_t i = 0; i < link.locals; ++i)
        add(block->GetLocalParameter(static_cast<int>(i)), local_operand);

    link.input = link.operands.data();
    link.output = link.input + link.inputs;
    link.local = link.output + link.outputs;
    link.copies = link.all_copies.data();
    link.target = {};
    link.target_class = 0;
    if (CKParameterIn* target = block->GetTargetParameter()) {
        link.target = input_operand(target, link);
        link.target_class = block->GetCKContext()->GetParameterManager()->TypeToClassID(target->GetType());
    }
}

bool Link::same(const Link& o) const {
    return inputs == o.inputs && outputs == o.outputs && locals == o.locals && operands == o.operands &&
           all_copies == o.all_copies && target == o.target && target_class == o.target_class && entries == o.entries &&
           values == o.values;
}

}  // namespace reck2::blocks
