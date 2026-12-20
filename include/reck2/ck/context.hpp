#pragma once

// The handle layer's context (docs/impl/n1-handles.md H3).
//
// The CK classes are the Ballanced headers' own, in the global namespace; the
// handle layer defines their member functions (src/ck). A header class cannot
// gain members, so everything reCK2 keeps lives in a class of its own derived
// from CKContext: CKCreateContext allocates a reck2::ck::Context and
// CKCloseContext deletes it. CKContext has no virtual functions, so the two
// are converted with static_cast only (context_of); every CKContext of a
// reCK2 build comes from CKCreateContext.
//
// One context is one VM: the module the entries live in and one handle per CK
// object, owned here. A handle reaches its entry the way CK reaches an object,
// by its CK_ID through its context (CKContext::GetObject): m_ID and m_Context
// are true from the handle's creation, and so is m_Name.

#include <map>
#include <memory>
#include <optional>

#include "CKAll.h"
#include "reck2/program/program.hpp"

namespace reck2::ck {

class Context : public CKContext {
public:
    Context(WIN_HANDLE window, int render_engine, CKDWORD flags);
    ~Context();
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;

    program::Module& module() { return module_; }

    // The handle of the behaviour entry `entry`, with the entry's CK_ID and
    // name. nullptr if the entry is not a live behaviour, has no CK_ID
    // (object_id 0) or its CK_ID already has a handle.
    CKBehavior* add_behavior(program::BehaviorId entry);

    // The entry `handle` stands for: the one its CK_ID was given to.
    std::optional<program::Ref> entry_of(const CKObject& handle) const;

private:
    struct Object {
        program::Ref entry;
        std::unique_ptr<CKObject> handle;
    };

    program::Module module_;
    std::map<CK_ID, Object> objects_;
};

// The reCK2 context behind a CKContext (see the head comment).
Context& context_of(CKContext& context);

// The entry a handle stands for, through its own m_Context and m_ID.
std::optional<program::Ref> entry_of(CKObject& handle);

}  // namespace reck2::ck
