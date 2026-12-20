#include "reck2/value/values.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <vector>

#include "reck2/program/flags.hpp"

namespace reck2::value {

using program::Guid;
using program::Param;
using program::ParamClass;
using program::ParamId;
using program::ParamInId;
namespace of = program::object_flags;

namespace {

// Takes an entry off the stack of calls in progress when its call returns.
struct Leave {
    std::vector<program::Ref>& active;
    ~Leave() { active.pop_back(); }
};

bool is_op_output(const Param& p) {
    return (p.object_flags & of::ParamOutParamOp) != 0;
}

}  // namespace

bool Values::enter(program::Ref entry) {
    // Without a cycle a DataChanged never runs inside another DataChanged of
    // the same parameter, nor a DoOperation inside one of the same operation
    // (the second propagation of a SetValue copier comes after the first, not
    // inside it). Re-entry is a cycle, where CK recurses until the stack
    // overflows.
    if (std::find(active_.begin(), active_.end(), entry) != active_.end())
        return false;
    active_.push_back(entry);
    return true;
}

// CKParameterLocal: a local flagged CK_PARAMETERIN_THIS holds its owner's
// CK_ID and refuses SetValue, CopyValue, GetWriteDataPtr and SetStringValue
// (CKParameterLocal.cpp). On an output parameter the bit is only a flag.
bool Values::is_myself_local(const Param& p) const {
    return p.cls == ParamClass::Local && (p.object_flags & of::ParamThis);
}

// CKParameterIn::GetRealSource (CKParameterIn.h). CK walks the shared chain
// with two pointers and gives NULL on a cycle; a bounded walk gives the same
// result. A stale handle is a dangling pointer in CK; it ends the walk here.
ParamId Values::real_source(ParamInId in) const {
    const program::ParamIn* p = m_.param_in(in);
    for (std::uint32_t steps = 0; p && p->is_shared(); ++steps) {
        if (steps > m_.entry_count())
            return {};
        p = m_.param_in(m_.as_param_in(p->source));
    }
    return p ? m_.as_param(p->source) : ParamId{};
}

// CKParameterIn::GetReadDataPtr: GetRealSource()->GetReadDataPtr() with the
// default update = TRUE (CKParameter.h).
std::span<const std::uint8_t> Values::read(ParamInId in) {
    const ParamId src = real_source(in);
    return src ? read(src, true) : std::span<const std::uint8_t>{};
}

// CKParameterOut::GetReadDataPtr calls Update() when update is set and the
// parameter is flagged CK_PARAMETEROUT_PARAMOP (CKParameterOut.cpp);
// CKParameter::GetReadDataPtr, which a local uses, ignores update.
std::span<const std::uint8_t> Values::read(ParamId p, bool update) {
    const Param* q = m_.param(p);
    if (!q)
        return {};
    if (update && q->cls == ParamClass::Out && is_op_output(*q))
        this->update(p);
    const auto v = store_.value(p);
    return v ? *v : std::span<const std::uint8_t>{};
}

// CKParameterIn::GetValue (CKParameterIn.h): NOTINITIALIZED without a real
// source, else the source's GetValue with update.
Result Values::get_value(ParamInId in, std::span<std::uint8_t> buf) {
    const ParamId src = real_source(in);
    return src ? get_value(src, buf, true) : Result::NotInitialized;
}

// CKParameterOut::GetValue (Update first, as GetReadDataPtr) and
// CKParameter::GetValue: NOTINITIALIZED for no buffer or size 0, else copy
// m_Size bytes (CKParameter.cpp).
// CK first refuses a NULL buf with INVALIDPARAMETER; a span has no NULL, so
// an empty buf is only refused by the size check below, after the value is
// found empty (NotInitialized) or non-empty (InvalidParameter).
Result Values::get_value(ParamId p, std::span<std::uint8_t> buf, bool update) {
    const Param* q = m_.param(p);
    if (!q)
        return Result::InvalidParameter;
    if (update && q->cls == ParamClass::Out && is_op_output(*q))
        this->update(p);
    const auto v = store_.value(p);
    if (!v || v->empty())
        return Result::NotInitialized;
    if (buf.size() < v->size())
        return Result::InvalidParameter;
    std::copy(v->begin(), v->end(), buf.begin());
    return Result::Ok;
}

// CKParameterLocal::GetWriteDataPtr refuses a "myself" local;
// CKParameter::GetWriteDataPtr gives m_Buffer and does not propagate.
std::span<std::uint8_t> Values::write_ptr(ParamId p) {
    const Param* q = m_.param(p);
    if (!q || is_myself_local(*q))
        return {};
    return store_.value_mut(p);
}

// CKParameterLocal::SetValue (refuses "myself"), CKParameter::SetValue and
// CKParameterOut::SetValue (DataChanged after CK_OK).
Result Values::set_value(ParamId p, const std::uint8_t* buf, std::int32_t size) {
    const Param* q = m_.param(p);
    if (!q || is_myself_local(*q))
        return Result::InvalidParameter;
    const bool out = q->cls == ParamClass::Out;
    const auto current = store_.value(p);
    if (!current)
        return Result::NotInitialized;  // no state; see the header
    if (size > 0 && static_cast<std::size_t>(size) != current->size()) {
        // CKParameter::SetValue reallocates; the new buffer is uninitialised
        // in CK when buf is NULL, zero here.
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size), 0);
        if (buf)
            std::memcpy(bytes.data(), buf, bytes.size());
        store_.set_value_raw(p, bytes);
    } else {
        if (current->empty())
            return Result::NotInitialized;
        if (buf)  // memmove: buf may point into the store
            std::memmove(store_.value_mut(p).data(), buf, current->size());
    }
    if (out)
        data_changed(p);
    return Result::Ok;
}

// The destination type's CopyFunction (CKCallbackFunctions.cpp).
void Values::copy_bytes(const TypeDesc& t, ParamId dest, ParamId src) {
    const auto s = store_.value(src);
    const std::span<const std::uint8_t> from = s ? *s : std::span<const std::uint8_t>{};
    switch (t.copy) {
    case CopyKind::SetValue: {
        // CK_ParameterCopier_SetValue: dest->SetValue(src->m_Buffer,
        // src->m_Size), a virtual call, so an output destination propagates
        // here and again when CopyValue returns. The bytes are copied out
        // first because the write can move value storage.
        const std::vector<std::uint8_t> bytes(from.begin(), from.end());
        set_value(dest, bytes.empty() ? nullptr : bytes.data(), static_cast<std::int32_t>(bytes.size()));
        break;
    }
    case CopyKind::Dword: {
        // CK_ParameterCopier_Dword copies four bytes whatever the sizes; a
        // shorter value on either side is undefined in CK and skipped here.
        const std::span<std::uint8_t> to = store_.value_mut(dest);
        if (to.size() >= 4 && from.size() >= 4)
            std::memmove(to.data(), from.data(), 4);
        break;
    }
    case CopyKind::Memcpy: {
        // CK_ParameterCopier_Memcpy copies dest->m_Size bytes; past the end of
        // a shorter source is undefined in CK and not copied here.
        const std::span<std::uint8_t> to = store_.value_mut(dest);
        const std::size_t n = std::min(to.size(), from.size());
        if (n > 0)
            std::memmove(to.data(), from.data(), n);
        break;
    }
    case CopyKind::Nope:
        break;
    case CopyKind::Custom:
        if (t.custom_copy)
            t.custom_copy(*this, dest, src);
        break;
    }
}

// CKParameterLocal::CopyValue (refuses "myself"), CKParameter::CopyValue
// (NULL source, IsCompatibleWith, Update of an operation-output source when
// asked, then the destination type's copier) and CKParameterOut::CopyValue
// (DataChanged after CK_OK).
Result Values::copy_value(ParamId dest, ParamId src, bool update) {
    const Param* d = m_.param(dest);
    const Param* s = m_.param(src);
    if (!d || !s || is_myself_local(*d))
        return Result::InvalidParameter;
    if (!types_.is_compatible(d->type, s->type))
        return Result::InvalidParameterType;
    // CK tests the flag, not the class: it casts any flagged source to
    // CKParameterOut and calls Update.
    if (update && is_op_output(*s))
        this->update(src);
    const TypeDesc* t = types_.type(d->type);
    if (!t)
        return Result::InvalidParameterType;  // CK calls a NULL CopyFunction
    if (!store_.value(dest))
        return Result::NotInitialized;  // no state; see the header
    // A copier may run any code (a custom copier, a destination's SetValue):
    // nothing read from the module before it is used after it.
    const bool out = d->cls == ParamClass::Out;
    copy_bytes(*t, dest, src);
    if (out)
        data_changed(dest);
    return Result::Ok;
}

// CKParameterOut::DataChanged (CKParameterOut.cpp): CopyValue(this, FALSE)
// into every destination in m_Destinations order; a refusal (a "myself"
// local, an incompatible type) is ignored. A CopyValue may run any code (a
// custom copier, an operation, a destination's own propagation), so the list
// is read again by position at every step and no reference into the module
// is held across the call. A change to the list during the loop is undefined
// in CK: m_Destinations is an XSArray, whose XInsert and XRemove allocate a
// new buffer on every call, so the iterator dangles. Reading by position is
// this library's choice: a destination appended meanwhile is visited, one
// removed shifts the rest (graph-bytecode.md 8.3).
void Values::data_changed(ParamId out) {
    if (!m_.param(out) || !enter(out))
        return;
    Leave leave{active_};
    for (std::size_t i = 0;; ++i) {
        const Param* q = m_.param(out);
        if (!q || i >= q->destinations.size())
            break;
        const ParamId dest = q->destinations[i];
        if (m_.param(dest))
            copy_value(dest, out, false);
    }
}

// CKParameterOut::Update (CKParameterOut.cpp): DoOperation of the owner when
// the owner is a parameter operation. CK also skips a parameter that is being
// deleted; the module has no such state.
void Values::update(ParamId out) {
    const Param* q = m_.param(out);
    if (!q)
        return;
    const program::OperationId op = m_.as_operation(q->owner);
    if (op)
        evaluate(op);
}

namespace {

// The GUID CKParameterIn::GetGUID reports for an input of an operation
// (CKParameterOperation::Update, DoOperation): CKPGUID_NONE for a missing
// parameter, the zero GUID for an unregistered type (a NULL m_ParamType).
Guid reported_in(const program::Module& m, const TypeRegistry& types, ParamInId in) {
    const program::ParamIn* p = m.param_in(in);
    return p ? types.reported(p->type) : GuidNone;
}

}  // namespace

// CKParameterOperation::Update (CKParameterOperation.cpp), the lookup:
// GetOperationFunction for (out, in1, in2), else for (out, in2, in1), which
// DoOperation then calls with the inputs swapped. The names, owners and the
// operation-output flag Update also writes are program fields
// (program::update_operation).
bool Values::bind(program::OperationId op) {
    const program::Operation* o = m_.operation(op);
    state::OperationState* s = store_.operation(op);
    if (!o || !s)
        return false;
    const Guid g1 = reported_in(m_, types_, o->in1);
    const Guid g2 = reported_in(m_, types_, o->in2);
    const program::Param* out = m_.param(o->out);
    const Guid gout = out ? types_.reported(out->type) : GuidNone;
    s->function = types_.find_operation(o->operation, gout, g1, g2);
    s->swapped = false;
    if (!s->function) {
        s->function = types_.find_operation(o->operation, gout, g2, g1);
        s->swapped = s->function != 0;
    }
    return true;
}

// CKParameterOperation::DoOperation (CKParameterOperation.cpp), with the
// function and the swap Update bound (bind).
Result Values::evaluate(program::OperationId op) {
    const program::Operation* o = m_.operation(op);
    const state::OperationState* s = store_.operation(op);
    if (!o || !s)
        return Result::InvalidParameter;
    if (!enter(op))
        return Result::NotInitialized;
    Leave leave{active_};

    const ParamInId in1 = m_.param_in(o->in1) ? o->in1 : ParamInId{};
    const ParamInId in2 = m_.param_in(o->in2) ? o->in2 : ParamInId{};
    const ParamId out = m_.param(o->out) ? o->out : ParamId{};
    const bool swapped = s->swapped;
    const OperationFn* fn = types_.operation_function(s->function);

    if (!fn) {
        // No function: copy In1's real source into Out, with update.
        if (in1 && out) {
            const ParamId src = real_source(in1);
            if (src)
                copy_value(out, src, true);
        }
        return Result::NotInitialized;
    }
    if (in1 && reported_in(m_, types_, in1) != GuidNone && !real_source(in1))
        return Result::NotInitialized;
    if (in2 && reported_in(m_, types_, in2) != GuidNone && !real_source(in2))
        return Result::NotInitialized;

    if (swapped)
        (*fn)(*this, out, in2, in1);
    else
        (*fn)(*this, out, in1, in2);
    if (out)
        data_changed(out);
    return Result::Ok;
}

}  // namespace reck2::value
