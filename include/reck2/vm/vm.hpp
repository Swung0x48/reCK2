#pragma once

// One VM (docs/impl/n1-handles.md H1, H4, H10; n3-compile.md C2): the module
// every root's entries live in, their state, the type and kernel registries,
// one interpreter, the compiled code with the driver that runs the graphs in
// it, the behaviour manager, and the object table that finds an entry by its
// CK_ID. Whoever drives the VM (the oracle replay, the CK layer's
// reck2::ck::Context) uses these members directly; there is one of each per
// VM and nothing global.

#include <cstdint>
#include <map>
#include <memory>

#include "reck2/interp/interpreter.hpp"
#include "reck2/interp/kernel.hpp"
#include "reck2/interp/manager.hpp"
#include "reck2/lean/cache.hpp"
#include "reck2/own/nodes.hpp"
#include "reck2/program/program.hpp"
#include "reck2/state/store.hpp"
#include "reck2/value/types.hpp"
#include "reck2/vm/graph_driver.hpp"

namespace reck2::vm {

// One CK object: its entry and, once the CK layer made it, the object itself
// (a CKObject, which the core never looks into). The object belongs to the row: erasing the row, when the entry is freed and its
// CK_ID may name another object, destroys it, so an object never outlives its
// entry or answers for a CK_ID handed out again.
struct Object {
    program::Ref entry;
    std::shared_ptr<void> handle;
};

using ObjectTable = std::map<std::uint32_t, Object>;  // CK_ID -> object

struct Vm {
    Vm() : own_(std::make_unique<own::Scripts>()), module(own_->module), store(own_->nodes) {}
    // On scripts somebody else keeps (own::Engine).
    explicit Vm(own::Scripts& scripts) : module(scripts.module), store(scripts.nodes) {}
    Vm(const Vm&) = delete;  // the interpreter holds references to the members
    Vm& operator=(const Vm&) = delete;

private:
    std::unique_ptr<own::Scripts> own_;

public:
    program::Module& module;
    state::Store store;
    value::TypeRegistry types;
    interp::KernelRegistry kernels;
    interp::Interpreter interp{module, store, types, kernels};
    lean::Cache cache;
    GraphDriver lean{module, interp, cache};  // runs every graph
    interp::BehaviorManager manager{interp};
    ObjectTable objects;
    // The last CK_ID the VM handed out (CKObjectManager::m_ObjectCount): the
    // CK layer gives a new object the next one (Context, its creation
    // half of CKObjectManager::RegisterObject). Nothing is destroyed through
    // the VM yet, so no CK_ID is freed for reuse. Objects that come with
    // their CK_IDs (the oracle replay's) do not move it.
    std::uint32_t last_object_id = 0;
    // The last host number handed out (program::Kernel::host, registered in
    // `kernels`): whoever names a function no prototype gives takes the next
    // one, so that two users of one VM never name two functions alike.
    std::uint32_t last_host = 0;
};

}  // namespace reck2::vm
