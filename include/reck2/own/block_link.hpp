#pragma once

// The address table of one block (docs/spec/block-table.md section 3): where the values of its parameters are, resolved
// once from the block as it is wired. It hangs on the block (CKBehavior::link_) while it holds. The members of
// CKBehavior that blocks call all the time ask it first, and so do the views (blocks/view.hpp). The block's ports need
// no table: their words lie in its record, and the block has its address.
//
// A table names memory it does not own. Class Kernels (blocks/kernels.hpp) makes it and takes it away before that memory
// goes or the wiring changes; one taken away while its block runs lives on until the call has returned.

#include <cstdint>
#include <cstring>

#include "CKAll.h"

#include "reck2/state/mark.hpp"

// What a run by a kernel reads of it lies in one cache line.
struct alignas(64) CKBlockLink {
    // What CK does after an output is written: the bytes also go here, in CKParameterOut::DataChanged's order, the
    // destinations of destinations included.
    struct Copy {
        const void* to = nullptr;
        std::uint32_t bytes = 0;
        bool operator==(const Copy&) const = default;
    };
    // One parameter. data is null when only the class's own functions do it right: no source, a source an operation
    // computes, a value that changes size, a destination whose type has a copy function of its own.
    struct Operand {
        const void* data = nullptr;
        std::uint32_t size = 0;
        std::uint32_t first = 0;  // outputs: copies[first, first + count)
        std::uint32_t count = 0;
        CKObject* object = nullptr;  // the parameter itself; null: the block has none there
        bool operator==(const Operand&) const = default;
        void write(const void* from) const { put(data, from, size); }
        // For who asks with CK's raw functions: whatever it asked for, it can write through it.
        void* lend() const { return reck2::state::lend(data, size); }
        // Nobody writes through the handle a block gets for reading.
        void* lend(CKLoan how) const { return how == CKLoan::Read ? const_cast<void*>(data) : lend(); }
    };

    CKBEHAVIORFCT kernel = nullptr;  // what the block runs by; null: its own function
    // Set only while its kernel runs (view.hpp, CKBehavior::Run): the outputs the block opens are bits here, output 0
    // the lowest, not in their words.
    std::uint64_t* opened = nullptr;
    std::uint32_t inputs = 0, outputs = 0, locals = 0;
    CK_CLASSID target_class = 0;  // what the target must be (CKBehavior::GetTarget)
    const Operand* input = nullptr;
    const Operand* output = nullptr;
    const Operand* local = nullptr;
    const Copy* copies = nullptr;
    Operand target;  // the target parameter's value; null as above, or no target parameter

    // The parameter at a place; nullptr: ask the class.
    const Operand* input_at(int pos) const { return at(input, inputs, pos); }
    const Operand* output_at(int pos) const { return at(output, outputs, pos); }
    const Operand* local_at(int pos) const { return at(local, locals, pos); }

    // The parameter object at a place; null outside the list too, as the class gives.
    CKObject* input_object(int pos) const { return object(input, inputs, pos); }
    CKObject* output_object(int pos) const { return object(output, outputs, pos); }
    CKObject* local_object(int pos) const { return object(local, locals, pos); }

    // Most values are a word.
    static void copy(void* to, const void* from, std::uint32_t bytes) {
        if (bytes == sizeof(CKDWORD))
            std::memcpy(to, from, sizeof(CKDWORD));
        else
            std::memcpy(to, from, bytes);
    }
    static void put(const void* to, const void* from, std::uint32_t bytes) {
        if (bytes == sizeof(CKDWORD))
            reck2::state::write(to, from, sizeof(CKDWORD));
        else
            reck2::state::write(to, from, bytes);
    }
    // CKParameterOut::DataChanged of an output.
    void send(const Operand& o) const {
        for (const Copy *c = copies + o.first, *end = c + o.count; c != end; ++c)
            put(c->to, o.data, c->bytes);
    }

private:
    static CKObject* object(const Operand* list, std::uint32_t count, int pos) {
        return static_cast<std::uint32_t>(pos) < count ? list[pos].object : nullptr;
    }
    static const Operand* at(const Operand* list, std::uint32_t count, int pos) {
        return static_cast<std::uint32_t>(pos) < count && list[pos].data ? &list[pos] : nullptr;
    }
};
